// tools/decode.cpp
// Decode and pretty-print raw ITCH messages from a file.
//
// Usage:
//   decode <itch_file> [--max-msgs <N>] [--type <TYPE>] [--verbose]
//
// Prints each ITCH message to stdout in a human-readable format.
// Useful for debugging and verifying parser correctness.
//
// Example:
//   decode 20231103.NASDAQ_ITCH50.gz --max-msgs 1000 --type A

#include "replay/replay_engine.hpp"
#include "itch/fields.hpp"
#include "util/timestamp.hpp"

#include <iostream>
#include <iomanip>
#include <string>
#include <atomic>
#include <cstdlib>

using namespace itch;
using namespace itch::replay;

static std::atomic<uint64_t> msg_count{0};
static uint64_t max_msgs = UINT64_MAX;
static std::string type_filter;

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------
static std::string price_str(uint32_t raw) {
    char buf[32];
    snprintf(buf, sizeof(buf), "%.4f", raw / 10000.0);
    return buf;
}

static std::string ts_str(uint64_t ns) {
    return ts::format(ns);
}

// ---------------------------------------------------------------------------
// Print handlers
// ---------------------------------------------------------------------------
static void print_system_event(const ParsedSystemEvent& m) {
    std::cout << ts_str(m.timestamp_ns) << " [S] SystemEvent"
              << " locate=" << m.stock_locate
              << " code=" << m.event_code << "\n";
}

static void print_stock_dir(const ParsedStockDirectory& m) {
    std::cout << ts_str(m.timestamp_ns) << " [R] StockDirectory"
              << " locate=" << m.stock_locate
              << " symbol=" << m.stock
              << " market=" << m.market_category
              << " status=" << m.financial_status
              << " lot=" << m.round_lot_size << "\n";
}

static void print_add_order(const ParsedAddOrder& m) {
    ++msg_count;
    std::cout << ts_str(m.timestamp_ns) << " [A] AddOrder"
              << " ref=" << m.order_ref_number
              << " " << m.buy_sell
              << " " << m.shares << "@" << price_str(m.price)
              << " sym=" << m.stock
              << " loc=" << m.stock_locate << "\n";
}

static void print_add_order_mpid(const ParsedAddOrderMPID& m) {
    ++msg_count;
    std::cout << ts_str(m.timestamp_ns) << " [F] AddOrderMPID"
              << " ref=" << m.order_ref_number
              << " " << m.buy_sell
              << " " << m.shares << "@" << price_str(m.price)
              << " sym=" << m.stock
              << " mpid=" << m.attribution << "\n";
}

static void print_executed(const ParsedOrderExecuted& m) {
    ++msg_count;
    std::cout << ts_str(m.timestamp_ns) << " [E] OrderExecuted"
              << " ref=" << m.order_ref_number
              << " shares=" << m.executed_shares
              << " match=" << m.match_number << "\n";
}

static void print_executed_price(const ParsedOrderExecutedWithPrice& m) {
    ++msg_count;
    std::cout << ts_str(m.timestamp_ns) << " [C] OrderExecutedWithPrice"
              << " ref=" << m.order_ref_number
              << " shares=" << m.executed_shares
              << " price=" << price_str(m.execution_price)
              << " printable=" << m.printable << "\n";
}

static void print_cancel(const ParsedOrderCancel& m) {
    ++msg_count;
    std::cout << ts_str(m.timestamp_ns) << " [X] OrderCancel"
              << " ref=" << m.order_ref_number
              << " cancelled=" << m.cancelled_shares << "\n";
}

static void print_delete(const ParsedOrderDelete& m) {
    ++msg_count;
    std::cout << ts_str(m.timestamp_ns) << " [D] OrderDelete"
              << " ref=" << m.order_ref_number << "\n";
}

static void print_replace(const ParsedOrderReplace& m) {
    ++msg_count;
    std::cout << ts_str(m.timestamp_ns) << " [U] OrderReplace"
              << " old_ref=" << m.original_order_ref_number
              << " new_ref=" << m.new_order_ref_number
              << " " << m.shares << "@" << price_str(m.price) << "\n";
}

static void print_trade(const ParsedTrade& m) {
    ++msg_count;
    std::cout << ts_str(m.timestamp_ns) << " [P] Trade"
              << " " << m.buy_sell
              << " " << m.shares << "@" << price_str(m.price)
              << " sym=" << m.stock
              << " match=" << m.match_number << "\n";
}

static void print_cross_trade(const ParsedCrossTrade& m) {
    ++msg_count;
    std::cout << ts_str(m.timestamp_ns) << " [Q] CrossTrade"
              << " shares=" << m.shares
              << " price=" << price_str(m.cross_price)
              << " sym=" << m.stock
              << " type=" << m.cross_type << "\n";
}

static void print_broken_trade(const ParsedBrokenTrade& m) {
    ++msg_count;
    std::cout << ts_str(m.timestamp_ns) << " [B] BrokenTrade"
              << " match=" << m.match_number << "\n";
}

static void print_noii(const ParsedNOII& m) {
    ++msg_count;
    std::cout << ts_str(m.timestamp_ns) << " [I] NOII"
              << " paired=" << m.paired_shares
              << " imbalance=" << m.imbalance_shares
              << " dir=" << m.imbalance_direction
              << " sym=" << m.stock
              << " near=" << price_str(m.near_price)
              << " far=" << price_str(m.far_price) << "\n";
}

// ---------------------------------------------------------------------------
// Check limit after each print
// ---------------------------------------------------------------------------
static void check_limit() {
    if (msg_count >= max_msgs) {
        std::cout << "\n[Reached message limit: " << max_msgs << "]\n";
        std::exit(0);
    }
}

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------
int main(int argc, char* argv[]) {
    if (argc < 2) {
        std::cerr << "Usage: decode <itch_file> [--max-msgs N] [--type TYPE] [--verbose]\n"
                  << "  --max-msgs N   Stop after N relevant messages\n"
                  << "  --type TYPE    Filter to message type (A,F,E,C,X,D,U,P,Q,B,I,R,S)\n";
        return 1;
    }

    std::string itch_file = argv[1];
    bool verbose = false;

    for (int i = 2; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--max-msgs" && i+1 < argc) {
            max_msgs = std::stoull(argv[++i]);
        } else if (a == "--type" && i+1 < argc) {
            type_filter = argv[++i];
        } else if (a == "--verbose") {
            verbose = true;
        }
    }

    ReplayEngine engine;

    // Register print handlers (filtered by --type if specified)
    auto want = [](const std::string& t, char c) {
        return t.empty() || t.find(c) != std::string::npos;
    };

    if (want(type_filter, 'S'))
        engine.on_system_event([](const ParsedSystemEvent& m) { print_system_event(m); check_limit(); });
    if (want(type_filter, 'R'))
        engine.on_stock_directory([](const ParsedStockDirectory& m) { print_stock_dir(m); check_limit(); });
    if (want(type_filter, 'A'))
        engine.on_add_order([](const ParsedAddOrder& m) { print_add_order(m); check_limit(); });
    if (want(type_filter, 'F'))
        engine.on_add_order_mpid([](const ParsedAddOrderMPID& m) { print_add_order_mpid(m); check_limit(); });
    if (want(type_filter, 'E'))
        engine.on_order_executed([](const ParsedOrderExecuted& m) { print_executed(m); check_limit(); });
    if (want(type_filter, 'C'))
        engine.on_order_executed_with_price([](const ParsedOrderExecutedWithPrice& m) { print_executed_price(m); check_limit(); });
    if (want(type_filter, 'X'))
        engine.on_order_cancel([](const ParsedOrderCancel& m) { print_cancel(m); check_limit(); });
    if (want(type_filter, 'D'))
        engine.on_order_delete([](const ParsedOrderDelete& m) { print_delete(m); check_limit(); });
    if (want(type_filter, 'U'))
        engine.on_order_replace([](const ParsedOrderReplace& m) { print_replace(m); check_limit(); });
    if (want(type_filter, 'P'))
        engine.on_trade([](const ParsedTrade& m) { print_trade(m); check_limit(); });
    if (want(type_filter, 'Q'))
        engine.on_cross_trade([](const ParsedCrossTrade& m) { print_cross_trade(m); check_limit(); });
    if (want(type_filter, 'B'))
        engine.on_broken_trade([](const ParsedBrokenTrade& m) { print_broken_trade(m); check_limit(); });
    if (want(type_filter, 'I'))
        engine.on_noii([](const ParsedNOII& m) { print_noii(m); check_limit(); });

    try {
        auto stats = engine.replay(itch_file);
        if (verbose) {
            std::cerr << "\nTotal packets: "  << stats.total_packets
                      << "  messages: " << stats.total_messages
                      << "  time: " << std::fixed << std::setprecision(2)
                      << stats.elapsed_seconds << "s\n";
        }
    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << "\n";
        return 1;
    }

    return 0;
}
