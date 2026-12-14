// tools/book_snapshot.cpp
// Print the limit order book state at a given timestamp.
//
// Replays the ITCH file up to the specified timestamp, then prints the
// book depth table for the requested symbol.
//
// Usage:
//   book_snapshot <itch_file> --symbol <SYM> --time <HH:MM:SS>
//
// Options:
//   --symbol <SYM>  Symbol to display (required)
//   --time <TIME>   Target time as HH:MM:SS or nanoseconds (default: end of file)
//   --depth <N>     Number of price levels to show (default: 10)
//   --csv           Output in CSV format instead of table format
//
// Example:
//   ./book_snapshot 20231103.NASDAQ_ITCH50.gz --symbol AAPL --time 10:30:00

#include "replay/replay_engine.hpp"
#include "book/book_builder.hpp"
#include "book/book_snapshot.hpp"
#include "util/timestamp.hpp"

#include <iostream>
#include <string>
#include <cstdlib>
#include <cstring>
#include <climits>
#include <iomanip>

using namespace itch;
using namespace itch::replay;
using namespace itch::book;

// ---------------------------------------------------------------------------
// Parse time string "HH:MM:SS" to nanoseconds since midnight
// ---------------------------------------------------------------------------
static uint64_t parse_time(const std::string& s) {
    // Try to parse as plain nanoseconds first
    if (s.find(':') == std::string::npos) {
        return std::stoull(s);
    }

    // Parse HH:MM:SS
    int h = 0, m = 0, sec = 0;
    if (sscanf(s.c_str(), "%d:%d:%d", &h, &m, &sec) != 3) {
        std::cerr << "Invalid time format: " << s << " (expected HH:MM:SS)\n";
        std::exit(1);
    }
    return (uint64_t)h * 3600 * 1'000'000'000ULL
         + (uint64_t)m *   60 * 1'000'000'000ULL
         + (uint64_t)sec     * 1'000'000'000ULL;
}

int main(int argc, char* argv[]) {
    if (argc < 2) {
        std::cerr << "Usage: book_snapshot <itch_file> --symbol SYM [options]\n"
                  << "  --symbol <SYM>   Symbol (required)\n"
                  << "  --time <TIME>    HH:MM:SS or nanoseconds (default: end)\n"
                  << "  --depth <N>      Price levels to show (default: 10)\n"
                  << "  --csv            CSV output\n";
        return 1;
    }

    std::string itch_file = argv[1];
    std::string symbol;
    uint64_t target_ns = UINT64_MAX;
    int depth = 10;
    bool csv_output = false;

    for (int i = 2; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--symbol" && i+1 < argc)  symbol     = argv[++i];
        else if (a == "--time" && i+1 < argc) target_ns = parse_time(argv[++i]);
        else if (a == "--depth" && i+1 < argc) depth    = std::stoi(argv[++i]);
        else if (a == "--csv")                 csv_output = true;
    }

    if (symbol.empty()) {
        std::cerr << "Error: --symbol is required\n";
        return 1;
    }

    BookBuilder book(symbol);
    bool stopped = false;
    uint64_t last_ts = 0;
    uint16_t target_locate = 0;

    ReplayEngine engine;

    // Resolve locate code from stock directory
    engine.on_stock_directory([&](const ParsedStockDirectory& msg) {
        if (std::string(msg.stock, strnlen(msg.stock, 8)) == symbol) {
            target_locate = msg.stock_locate;
        }
    });

    // Route book messages (check timestamp limit)
    auto check_ts = [&](uint64_t ts) -> bool {
        if (ts > target_ns) { stopped = true; return false; }
        last_ts = ts;
        return true;
    };

    auto locate_ok = [&](uint16_t loc) -> bool {
        // Only the requested symbol's messages. Until its Stock Directory
        // message has been seen (or if it never appears) nothing matches;
        // accepting everything mixed every stock into one book.
        return target_locate != 0 && loc == target_locate;
    };

    engine.on_add_order([&](const ParsedAddOrder& msg) {
        if (stopped || !locate_ok(msg.stock_locate)) return;
        if (!check_ts(msg.timestamp_ns)) return;
        book.on_add_order(msg);
    });

    engine.on_add_order_mpid([&](const ParsedAddOrderMPID& msg) {
        if (stopped || !locate_ok(msg.stock_locate)) return;
        if (!check_ts(msg.timestamp_ns)) return;
        book.on_add_order_mpid(msg);
    });

    engine.on_order_executed([&](const ParsedOrderExecuted& msg) {
        if (stopped || !locate_ok(msg.stock_locate)) return;
        if (!check_ts(msg.timestamp_ns)) return;
        book.on_order_executed(msg);
    });

    engine.on_order_executed_with_price([&](const ParsedOrderExecutedWithPrice& msg) {
        if (stopped || !locate_ok(msg.stock_locate)) return;
        if (!check_ts(msg.timestamp_ns)) return;
        book.on_order_executed_with_price(msg);
    });

    engine.on_order_cancel([&](const ParsedOrderCancel& msg) {
        if (stopped || !locate_ok(msg.stock_locate)) return;
        if (!check_ts(msg.timestamp_ns)) return;
        book.on_order_cancel(msg);
    });

    engine.on_order_delete([&](const ParsedOrderDelete& msg) {
        if (stopped || !locate_ok(msg.stock_locate)) return;
        if (!check_ts(msg.timestamp_ns)) return;
        book.on_order_delete(msg);
    });

    engine.on_order_replace([&](const ParsedOrderReplace& msg) {
        if (stopped || !locate_ok(msg.stock_locate)) return;
        if (!check_ts(msg.timestamp_ns)) return;
        book.on_order_replace(msg);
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

    // Print snapshot
    uint64_t snap_ts = (last_ts > 0) ? last_ts : 0;
    auto snap = BookSnapshot::capture(book, snap_ts, depth);

    if (csv_output) {
        std::cout << BookSnapshot::csv_header() << "\n"
                  << snap.to_csv_row()          << "\n";
    } else {
        snap.print(std::cout, depth);
    }

    return 0;
}
