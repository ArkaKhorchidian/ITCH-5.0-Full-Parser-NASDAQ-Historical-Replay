// tools/stats.cpp
// Compute and display microstructure statistics for a symbol/day.
//
// Usage:
//   stats <itch_file> --symbol <SYM> [options]
//
// Options:
//   --symbol <SYM>    Symbol to analyze (required)
//   --csv             Output results as CSV
//   --no-micro        Skip microstructure calculations
//
// Output (default: human-readable table):
//   Symbol, trading session statistics, microstructure metrics (Kyle's
//   lambda, Amihud ILLIQ, TOI), spread statistics, trade statistics.
//
// Example:
//   ./stats 20231103.NASDAQ_ITCH50.gz --symbol AAPL

#include "replay/replay_engine.hpp"
#include "book/book_builder.hpp"
#include "analytics/spread_tracker.hpp"
#include "analytics/trade_stats.hpp"
#include "analytics/order_flow.hpp"
#include "analytics/microstructure.hpp"
#include "itch/fields.hpp"
#include "util/timestamp.hpp"

#include <iostream>
#include <iomanip>
#include <string>
#include <cstdlib>

using namespace itch;
using namespace itch::replay;
using namespace itch::book;
using namespace itch::analytics;

int main(int argc, char* argv[]) {
    if (argc < 2) {
        std::cerr << "Usage: stats <itch_file> --symbol SYM [--csv] [--no-micro]\n";
        return 1;
    }

    std::string itch_file = argv[1];
    std::string symbol;
    bool csv_output = false;
    bool no_micro   = false;

    for (int i = 2; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--symbol" && i+1 < argc) symbol = argv[++i];
        else if (a == "--csv")   csv_output = true;
        else if (a == "--no-micro") no_micro = true;
    }

    if (symbol.empty()) {
        std::cerr << "Error: --symbol is required\n";
        return 1;
    }

    // Analytics objects
    BookBuilder         book(symbol);
    SpreadTracker       spread(symbol, 1'000'000'000ULL);
    TradeStats          trade_stats(symbol);
    OrderFlow           order_flow(symbol, 60'000'000'000ULL);
    MicrostructureCalc  micro(symbol);
    int64_t             prev_mid_x2 = -1;
    uint16_t            target_locate = 0;

    ReplayEngine engine;

    engine.on_stock_directory([&](const ParsedStockDirectory& msg) {
        std::string sym(msg.stock, strnlen(msg.stock, 8));
        if (sym == symbol) target_locate = msg.stock_locate;
    });

    auto locate_ok = [&](uint16_t loc) -> bool {
        // Only the requested symbol's messages. Until its Stock Directory
        // message has been seen (or if it never appears) nothing matches;
        // accepting everything mixed every stock into one book.
        return target_locate != 0 && loc == target_locate;
    };

    engine.on_add_order([&](const ParsedAddOrder& msg) {
        if (!locate_ok(msg.stock_locate)) return;
        book.on_add_order(msg);
        order_flow.on_add_order(msg);
    });

    engine.on_add_order_mpid([&](const ParsedAddOrderMPID& msg) {
        if (!locate_ok(msg.stock_locate)) return;
        book.on_add_order_mpid(msg);
        order_flow.on_add_order_mpid(msg);
    });

    engine.on_order_executed([&](const ParsedOrderExecuted& msg) {
        if (!locate_ok(msg.stock_locate)) return;

        int64_t mid_before = book.mid_price_x2();
        const auto* order  = book.find_order(msg.order_ref_number);
        char    side       = order ? aggressor_side(order->side) : 'B';
        int64_t px         = order ? order->price : 0;
        int64_t svol       = (side == 'B') ? (int64_t)msg.executed_shares
                                           : -(int64_t)msg.executed_shares;

        book.on_order_executed(msg);
        order_flow.on_order_executed(msg);

        if (mid_before > 0) {
            trade_stats.record(msg.timestamp_ns, msg.match_number,
                               side, msg.executed_shares, px, mid_before);

            if (book.has_two_sided_quote()) {
                spread.on_trade(msg.timestamp_ns, book.best_bid(), book.best_ask());
            }

            if (!no_micro) {
                int64_t mid_after = book.mid_price_x2();
                if (prev_mid_x2 > 0 && mid_after > 0) {
                    micro.add_observation(msg.timestamp_ns, prev_mid_x2, mid_after,
                                          svol, px, msg.executed_shares);
                }
                prev_mid_x2 = mid_after;
            }
        }
    });

    engine.on_order_executed_with_price([&](const ParsedOrderExecutedWithPrice& msg) {
        if (!locate_ok(msg.stock_locate)) return;
        int64_t mid_before = book.mid_price_x2();
        const auto* order = book.find_order(msg.order_ref_number);
        char side = order ? aggressor_side(order->side) : 'B';
        book.on_order_executed_with_price(msg);
        order_flow.on_order_executed_with_price(msg);
        if (mid_before > 0) {
            trade_stats.record(msg.timestamp_ns, msg.match_number,
                               side, msg.executed_shares,
                               (int64_t)msg.execution_price, mid_before);
        }
    });

    engine.on_order_cancel([&](const ParsedOrderCancel& msg) {
        if (!locate_ok(msg.stock_locate)) return;
        book.on_order_cancel(msg);
        order_flow.on_order_cancel(msg);
    });

    engine.on_order_delete([&](const ParsedOrderDelete& msg) {
        if (!locate_ok(msg.stock_locate)) return;
        book.on_order_delete(msg);
        order_flow.on_order_delete(msg);
    });

    engine.on_order_replace([&](const ParsedOrderReplace& msg) {
        if (!locate_ok(msg.stock_locate)) return;
        book.on_order_replace(msg);
        order_flow.on_order_replace(msg);
    });

    try {
        engine.replay(itch_file);
    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << "\n";
        return 1;
    }

    if (target_locate == 0) {
        std::cerr << "Error: symbol " << symbol
                  << " not found in the file's Stock Directory messages\n";
        return 1;
    }

    order_flow.finalize();
    micro.set_order_volumes(book.total_order_volume(), book.total_executed_volume());
    auto micro_m = micro.compute();

    if (csv_output) {
        // CSV output
        std::cout << MicrostructureMetrics::csv_header() << "\n"
                  << micro_m.to_csv_row(symbol)          << "\n";
    } else {
        // Human-readable report
        std::cout << "=== Microstructure Statistics: " << symbol << " ===\n\n";

        std::cout << "--- Order Book Activity ---\n"
                  << std::fixed << std::setprecision(0)
                  << "  Total adds:         " << book.add_count()        << "\n"
                  << "  Total executions:   " << book.execute_count()    << "\n"
                  << "  Total cancels:      " << book.cancel_count()     << "\n"
                  << "  Total deletes:      " << book.delete_count()     << "\n"
                  << "  Total replaces:     " << book.replace_count()    << "\n"
                  << "  Live orders:        " << book.order_count()      << "\n"
                  << "  Order volume:       " << book.total_order_volume()    << " shares\n"
                  << "  Executed volume:    " << book.total_executed_volume() << " shares\n"
                  << std::setprecision(2)
                  << "  TOI:                " << book.toi_ratio() * 100  << "%\n\n";

        std::cout << "--- Spread Statistics ---\n"
                  << "  Observations:       " << spread.observation_count() << "\n"
                  << "  Avg spread:         " << std::setprecision(4)
                                               << spread.avg_spread_bps() << " bps\n"
                  << "  TWA spread:         " << spread.time_weighted_avg_spread_bps() << " bps\n"
                  << "  Min spread:         " << spread.min_spread_bps() << " bps\n"
                  << "  Max spread:         " << spread.max_spread_bps() << " bps\n\n";

        std::cout << "--- Trade Statistics ---\n"
                  << "  Trade count:        " << trade_stats.trade_count()    << "\n"
                  << "  Buy volume:         " << trade_stats.buy_volume()     << " shares\n"
                  << "  Sell volume:        " << trade_stats.sell_volume()    << " shares\n"
                  << "  Avg trade size:     " << std::setprecision(1)
                                              << trade_stats.avg_trade_size() << " shares\n"
                  << "  Avg impact:         " << std::setprecision(4)
                                              << trade_stats.avg_impact_bps() << " bps\n"
                  << "  OFI:                " << std::setprecision(4)
                                              << trade_stats.order_flow_imbalance() << "\n\n";

        std::cout << "--- Microstructure ---\n" << micro_m.summary() << "\n";

        std::cout << "--- Price Impact by Trade Size ---\n";
        auto buckets = trade_stats.impact_by_size_bucket();
        for (const auto& [label, impact] : buckets) {
            std::cout << "  " << std::setw(12) << label << ": "
                      << std::setprecision(4) << impact << " bps\n";
        }

        std::cout << "--- Order Flow (session) ---\n"
                  << "  Session TOI:     " << std::setprecision(4)
                                           << order_flow.session_toi() * 100 << "%\n"
                  << "  Peak order rate: " << std::setprecision(1)
                                           << order_flow.peak_add_rate() << " orders/sec\n";
    }

    return 0;
}
