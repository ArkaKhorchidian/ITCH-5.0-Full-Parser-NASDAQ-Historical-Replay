// tools/replay.cpp
// Main CLI: replay a NASDAQ ITCH 5.0 file, build order books, and emit CSV.
//
// Usage:
//   replay <itch_file> [options]
//
// Options:
//   --symbol <SYM>       Focus on a specific symbol (default: all)
//   --spread <file>      Output spread CSV to <file>
//   --depth  <file>      Output depth CSV to <file>
//   --trades <file>      Output trade CSV to <file>
//   --flow   <file>      Output order flow CSV to <file>
//   --micro  <file>      Output microstructure metrics CSV to <file>
//   --depth-interval <s> Depth snapshot interval in seconds (default: 5)
//   --flow-bucket    <s> Order flow bucket size in seconds (default: 60)
//   --verbose            Print progress and statistics
//
// Example:
//   ./replay 20231103.NASDAQ_ITCH50.gz --symbol AAPL \
//            --spread spread_AAPL.csv \
//            --trades trades_AAPL.csv \
//            --micro  micro_AAPL.csv

#include "replay/replay_engine.hpp"
#include "book/book_builder.hpp"
#include "analytics/spread_tracker.hpp"
#include "analytics/depth_tracker.hpp"
#include "analytics/trade_stats.hpp"
#include "analytics/order_flow.hpp"
#include "analytics/microstructure.hpp"

#include <iostream>
#include <fstream>
#include <string>
#include <vector>
#include <unordered_map>
#include <optional>
#include <cstring>
#include <cstdlib>
#include <iomanip>
#include <chrono>

using namespace itch;
using namespace itch::replay;
using namespace itch::book;
using namespace itch::analytics;

// ---------------------------------------------------------------------------
// CLI argument parsing
// ---------------------------------------------------------------------------
struct Config {
    std::string itch_file;
    std::string symbol;
    std::optional<std::string> spread_out;
    std::optional<std::string> depth_out;
    std::optional<std::string> trades_out;
    std::optional<std::string> flow_out;
    std::optional<std::string> micro_out;
    uint64_t depth_interval_s = 5;
    uint64_t flow_bucket_s    = 60;
    bool verbose = false;
};

Config parse_args(int argc, char* argv[]) {
    Config cfg;
    if (argc < 2) {
        std::cerr << "Usage: replay <itch_file> [options]\n"
                  << "  --symbol <SYM>       Focus symbol\n"
                  << "  --spread <file>      Spread CSV output\n"
                  << "  --depth  <file>      Depth CSV output\n"
                  << "  --trades <file>      Trade CSV output\n"
                  << "  --flow   <file>      Order flow CSV output\n"
                  << "  --micro  <file>      Microstructure metrics CSV\n"
                  << "  --depth-interval <s> Depth snapshot interval (default: 5s)\n"
                  << "  --flow-bucket <s>    Flow bucket size (default: 60s)\n"
                  << "  --verbose            Verbose output\n";
        std::exit(1);
    }
    cfg.itch_file = argv[1];

    for (int i = 2; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--symbol" && i+1 < argc) {
            cfg.symbol = argv[++i];
        } else if (a == "--spread" && i+1 < argc) {
            cfg.spread_out = argv[++i];
        } else if (a == "--depth" && i+1 < argc) {
            cfg.depth_out = argv[++i];
        } else if (a == "--trades" && i+1 < argc) {
            cfg.trades_out = argv[++i];
        } else if (a == "--flow" && i+1 < argc) {
            cfg.flow_out = argv[++i];
        } else if (a == "--micro" && i+1 < argc) {
            cfg.micro_out = argv[++i];
        } else if (a == "--depth-interval" && i+1 < argc) {
            cfg.depth_interval_s = std::stoull(argv[++i]);
        } else if (a == "--flow-bucket" && i+1 < argc) {
            cfg.flow_bucket_s = std::stoull(argv[++i]);
        } else if (a == "--verbose") {
            cfg.verbose = true;
        } else {
            std::cerr << "Unknown option: " << a << "\n";
            std::exit(1);
        }
    }
    return cfg;
}

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------
int main(int argc, char* argv[]) {
    Config cfg = parse_args(argc, argv);

    // Spread/depth/trade/microstructure analytics describe one order book;
    // they are only meaningful for a single symbol.
    if (cfg.symbol.empty() &&
        (cfg.spread_out || cfg.depth_out || cfg.trades_out || cfg.micro_out)) {
        std::cerr << "Error: --spread, --depth, --trades and --micro require --symbol\n";
        return 1;
    }

    if (cfg.verbose) {
        std::cout << "ITCH 5.0 Replay Engine\n"
                  << "File: " << cfg.itch_file << "\n";
        if (!cfg.symbol.empty())
            std::cout << "Symbol filter: " << cfg.symbol << "\n";
        std::cout << std::flush;
    }

    // -----------------------------------------------------------------------
    // Set up analytics objects
    // -----------------------------------------------------------------------
    std::string sym = cfg.symbol.empty() ? "ALL" : cfg.symbol;

    BookBuilder         symbol_book(sym);
    SpreadTracker       spread(sym, 1'000'000'000ULL);
    DepthTracker        depth(sym, cfg.depth_interval_s * 1'000'000'000ULL);
    TradeStats          trade_stats(sym);
    OrderFlow           order_flow(sym, cfg.flow_bucket_s * 1'000'000'000ULL);
    MicrostructureCalc  micro(sym);
    int64_t             prev_mid_x2 = -1;

    // -----------------------------------------------------------------------
    // Set up replay engine and wire handlers
    // -----------------------------------------------------------------------
    ReplayEngine engine;

    if (!cfg.symbol.empty()) {
        engine.add_symbol_filter(cfg.symbol);
    }

    // Without --symbol every stock is replayed, each into its own book keyed
    // by stock locate. (Feeding all symbols into one book crossed it as soon
    // as two unrelated stocks' prices overlapped, aborting the replay.)
    std::unordered_map<uint16_t, BookBuilder> all_books;
    auto book_for = [&](uint16_t locate) -> BookBuilder& {
        if (!cfg.symbol.empty()) return symbol_book;
        auto it = all_books.find(locate);
        if (it == all_books.end()) {
            it = all_books.emplace(locate, BookBuilder(std::string(
                     engine.symbol_dir().symbol(locate)))).first;
        }
        return it->second;
    };

    // Add order → book
    engine.on_add_order([&](const ParsedAddOrder& msg) {
        if (!cfg.symbol.empty() && msg.stock_locate != 0) {
            auto sv = engine.symbol_dir().symbol(msg.stock_locate);
            if (sv != cfg.symbol) return;
        }
        BookBuilder& book = book_for(msg.stock_locate);
        book.on_add_order(msg);
        order_flow.on_add_order(msg);
    });

    engine.on_add_order_mpid([&](const ParsedAddOrderMPID& msg) {
        if (!cfg.symbol.empty()) {
            auto sv = engine.symbol_dir().symbol(msg.stock_locate);
            if (sv != cfg.symbol) return;
        }
        BookBuilder& book = book_for(msg.stock_locate);
        book.on_add_order_mpid(msg);
        order_flow.on_add_order_mpid(msg);
    });

    // Order executed → book + analytics
    engine.on_order_executed([&](const ParsedOrderExecuted& msg) {
        if (!cfg.symbol.empty()) {
            auto sv = engine.symbol_dir().symbol(msg.stock_locate);
            if (sv != cfg.symbol) return;
        }
        BookBuilder& book = book_for(msg.stock_locate);

        int64_t mid_before = book.mid_price_x2();
        const auto* order  = book.find_order(msg.order_ref_number);
        char side = order ? aggressor_side(order->side) : '?';  // resting side -> initiator
        int64_t px = order ? order->price : 0;

        book.on_order_executed(msg);

        int64_t mid_after = book.mid_price_x2();
        order_flow.on_order_executed(msg);

        if (mid_before > 0) {
            // Record trade
            int64_t signed_vol = (side == 'B') ? (int64_t)msg.executed_shares
                                                : -(int64_t)msg.executed_shares;
            trade_stats.record(msg.timestamp_ns, msg.match_number,
                               side, msg.executed_shares, px, mid_before);

            // Spread at trade time
            if (book.has_two_sided_quote()) {
                spread.on_trade(msg.timestamp_ns, book.best_bid(), book.best_ask());
            }

            // Micro observation
            if (prev_mid_x2 > 0 && mid_after > 0) {
                micro.add_observation(msg.timestamp_ns, prev_mid_x2, mid_after,
                                      signed_vol, px, msg.executed_shares);
            }
            prev_mid_x2 = mid_after;
        }

        // Depth update
        if (book.has_two_sided_quote()) {
            depth.update(msg.timestamp_ns, book);
        }
    });

    engine.on_order_executed_with_price([&](const ParsedOrderExecutedWithPrice& msg) {
        if (!cfg.symbol.empty()) {
            auto sv = engine.symbol_dir().symbol(msg.stock_locate);
            if (sv != cfg.symbol) return;
        }
        BookBuilder& book = book_for(msg.stock_locate);

        const auto* order = book.find_order(msg.order_ref_number);
        char side = order ? aggressor_side(order->side) : '?';  // resting side -> initiator
        int64_t mid_before = book.mid_price_x2();

        book.on_order_executed_with_price(msg);
        order_flow.on_order_executed_with_price(msg);

        if (mid_before > 0) {
            int64_t signed_vol = (side == 'B') ? (int64_t)msg.executed_shares
                                                : -(int64_t)msg.executed_shares;
            trade_stats.record(msg.timestamp_ns, msg.match_number,
                               side, msg.executed_shares,
                               (int64_t)msg.execution_price, mid_before);

            int64_t mid_after = book.mid_price_x2();
            if (prev_mid_x2 > 0 && mid_after > 0) {
                micro.add_observation(msg.timestamp_ns, prev_mid_x2, mid_after,
                                      signed_vol, (int64_t)msg.execution_price,
                                      msg.executed_shares);
            }
            prev_mid_x2 = mid_after;
        }
    });

    engine.on_order_cancel([&](const ParsedOrderCancel& msg) {
        if (!cfg.symbol.empty()) {
            auto sv = engine.symbol_dir().symbol(msg.stock_locate);
            if (sv != cfg.symbol) return;
        }
        BookBuilder& book = book_for(msg.stock_locate);
        book.on_order_cancel(msg);
        order_flow.on_order_cancel(msg);
    });

    engine.on_order_delete([&](const ParsedOrderDelete& msg) {
        if (!cfg.symbol.empty()) {
            auto sv = engine.symbol_dir().symbol(msg.stock_locate);
            if (sv != cfg.symbol) return;
        }
        BookBuilder& book = book_for(msg.stock_locate);
        book.on_order_delete(msg);
        order_flow.on_order_delete(msg);
    });

    engine.on_order_replace([&](const ParsedOrderReplace& msg) {
        if (!cfg.symbol.empty()) {
            auto sv = engine.symbol_dir().symbol(msg.stock_locate);
            if (sv != cfg.symbol) return;
        }
        BookBuilder& book = book_for(msg.stock_locate);
        book.on_order_replace(msg);
        order_flow.on_order_replace(msg);
    });

    // Periodic spread + depth ticks
    engine.on_system_event([&](const ParsedSystemEvent& msg) {
        if (symbol_book.has_two_sided_quote()) {
            spread.update(msg.timestamp_ns, symbol_book.best_bid(), symbol_book.best_ask(), false);
            depth.update(msg.timestamp_ns, symbol_book);
        }
    });

    // -----------------------------------------------------------------------
    // Run the replay
    // -----------------------------------------------------------------------
    if (cfg.verbose) {
        std::cout << "Starting replay...\n" << std::flush;
    }

    ReplayStats stats;
    try {
        stats = engine.replay(cfg.itch_file);
    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << "\n";
        return 1;
    }

    order_flow.finalize();

    // Finalize microstructure
    micro.set_order_volumes(symbol_book.total_order_volume(),
                            symbol_book.total_executed_volume());

    // Book statistics: the focus symbol's book, or the sum over all books.
    struct { uint64_t orders = 0, adds = 0, execs = 0, cancels = 0, deletes = 0,
             replaces = 0, errors = 0, order_vol = 0, exec_vol = 0; } totals;
    auto accumulate = [&totals](const BookBuilder& b) {
        totals.orders   += b.order_count();   totals.adds     += b.add_count();
        totals.execs    += b.execute_count(); totals.cancels  += b.cancel_count();
        totals.deletes  += b.delete_count();  totals.replaces += b.replace_count();
        totals.errors   += b.error_count();
        totals.order_vol += b.total_order_volume();
        totals.exec_vol  += b.total_executed_volume();
    };
    if (cfg.symbol.empty()) {
        for (const auto& [loc, b] : all_books) accumulate(b);
    } else {
        accumulate(symbol_book);
    }
    double toi = totals.order_vol ? static_cast<double>(totals.exec_vol) / totals.order_vol : 0.0;
    auto micro_metrics = micro.compute();

    // -----------------------------------------------------------------------
    // Print statistics
    // -----------------------------------------------------------------------
    if (cfg.verbose) {
        std::cout << "\n=== Replay Complete ===\n"
                  << "  Packets:      " << stats.total_packets    << "\n"
                  << "  Messages:     " << stats.total_messages   << "\n"
                  << "  Bytes:        " << stats.total_bytes      << "\n"
                  << "  Time:         " << std::fixed << std::setprecision(2)
                                        << stats.elapsed_seconds  << " s\n"
                  << "  Throughput:   " << std::setprecision(2)
                                        << stats.throughput_mps   << " M msg/sec\n"
                  << "  I/O rate:     " << stats.throughput_mbps  << " MB/sec\n"
                  << "  Gaps:         " << stats.gap_count        << "\n"
                  << "\n=== Book: " << sym << " ===\n"
                  << "  Orders tracked: " << totals.orders   << "\n"
                  << "  Adds:           " << totals.adds     << "\n"
                  << "  Executions:     " << totals.execs    << "\n"
                  << "  Cancels:        " << totals.cancels  << "\n"
                  << "  Deletes:        " << totals.deletes  << "\n"
                  << "  Replaces:       " << totals.replaces << "\n"
                  << "  Errors:         " << totals.errors   << "\n"
                  << "  TOI:            " << std::setprecision(4)
                                          << toi * 100 << "%\n";
        if (!cfg.symbol.empty()) {
            std::cout << "\n=== Microstructure ===\n" << micro_metrics.summary();
        } else {
            std::cout << "  Symbols:        " << all_books.size() << "\n";
        }
        std::cout << std::flush;

        // Print current book state
        if (symbol_book.has_two_sided_quote()) {
            std::cout << "\n=== Current Book State ===\n";
            auto snap = book::BookSnapshot::capture(symbol_book, 0, 5);
            snap.print(std::cout, 5);
        }
    }

    // -----------------------------------------------------------------------
    // Write CSV outputs
    // -----------------------------------------------------------------------
    if (cfg.spread_out) {
        std::ofstream f(*cfg.spread_out);
        if (f) { spread.write_csv(f); if (cfg.verbose) std::cout << "Spread CSV: " << *cfg.spread_out << "\n"; }
        else std::cerr << "Warning: failed to open " << *cfg.spread_out << "\n";
    }

    if (cfg.depth_out) {
        std::ofstream f(*cfg.depth_out);
        if (f) { depth.write_csv(f); if (cfg.verbose) std::cout << "Depth CSV: " << *cfg.depth_out << "\n"; }
        else std::cerr << "Warning: failed to open " << *cfg.depth_out << "\n";
    }

    if (cfg.trades_out) {
        std::ofstream f(*cfg.trades_out);
        if (f) { trade_stats.write_csv(f); if (cfg.verbose) std::cout << "Trades CSV: " << *cfg.trades_out << "\n"; }
        else std::cerr << "Warning: failed to open " << *cfg.trades_out << "\n";
    }

    if (cfg.flow_out) {
        std::ofstream f(*cfg.flow_out);
        if (f) { order_flow.write_csv(f); if (cfg.verbose) std::cout << "Flow CSV: " << *cfg.flow_out << "\n"; }
        else std::cerr << "Warning: failed to open " << *cfg.flow_out << "\n";
    }

    if (cfg.micro_out) {
        std::ofstream f(*cfg.micro_out);
        if (f) {
            f << MicrostructureMetrics::csv_header() << "\n"
              << micro_metrics.to_csv_row(sym) << "\n";
            if (cfg.verbose) std::cout << "Micro CSV: " << *cfg.micro_out << "\n";
        } else {
            std::cerr << "Warning: failed to open " << *cfg.micro_out << "\n";
        }
    }

    return 0;
}
