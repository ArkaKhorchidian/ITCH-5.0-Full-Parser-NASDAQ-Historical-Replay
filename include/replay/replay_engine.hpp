// include/replay/replay_engine.hpp
// Drive the ITCH parser through a complete trading-day file.
//
// ReplayEngine combines FileReader + PacketReader + Parser into a single
// pipeline that replays a full NASDAQ ITCH 5.0 file and dispatches all
// messages to registered handlers.
//
// Throughput target: > 5 million messages/second on a modern laptop.
// The hot path avoids allocation and virtual dispatch.
//
// Typical usage:
//   ReplayEngine engine;
//   engine.on_add_order([&](const ParsedAddOrder& msg) {
//       book.on_add_order(msg);
//   });
//   engine.on_trade([&](const ParsedTrade& msg) {
//       stats.record_trade(msg);
//   });
//   auto result = engine.replay("20231103.NASDAQ_ITCH50.gz");
//   std::cout << result.throughput_mps << " M msgs/sec\n";

#pragma once

#include "itch/parser.hpp"
#include "replay/file_reader.hpp"
#include "util/symbol_directory.hpp"

#include <string>
#include <chrono>
#include <functional>
#include <cstdint>

namespace itch {
namespace replay {

// ---------------------------------------------------------------------------
// Statistics returned after a completed replay
// ---------------------------------------------------------------------------
struct ReplayStats {
    uint64_t total_packets    = 0;  // MoldUDP64 packets processed
    uint64_t total_messages   = 0;  // Total ITCH messages dispatched
    uint64_t total_bytes      = 0;  // Compressed/raw bytes read from disk
    double   elapsed_seconds  = 0.0;
    double   throughput_mps   = 0.0;  // Million messages per second
    double   throughput_mbps  = 0.0;  // Megabytes per second (I/O)
    uint64_t gap_count        = 0;    // MoldUDP64 sequence gaps detected
    uint64_t duplicate_messages = 0;  // Already-seen sequence numbers skipped
    ParseStats parse_stats;           // Per-type message counts
};

// ---------------------------------------------------------------------------
// ReplayEngine: full-day ITCH file replay with callback dispatch.
//
// Thread-safety: not thread-safe. Use one engine per thread.
// ---------------------------------------------------------------------------
class ReplayEngine {
public:
    ReplayEngine();
    ~ReplayEngine() = default;

    // Non-copyable
    ReplayEngine(const ReplayEngine&)            = delete;
    ReplayEngine& operator=(const ReplayEngine&) = delete;

    // -----------------------------------------------------------------------
    // Handler registration — forwarded to the internal Parser.
    // Register only the message types you need; unregistered types are skipped.
    // -----------------------------------------------------------------------
    void on_system_event(Parser::SystemEventHandler h);
    void on_stock_directory(Parser::StockDirectoryHandler h);
    void on_stock_trading_action(Parser::StockTradingActionHandler h);
    void on_reg_sho_restriction(Parser::RegSHORestrictionHandler h);
    void on_add_order(Parser::AddOrderHandler h);
    void on_add_order_mpid(Parser::AddOrderMPIDHandler h);
    void on_order_executed(Parser::OrderExecutedHandler h);
    void on_order_executed_with_price(Parser::OrderExecutedWithPriceHandler h);
    void on_order_cancel(Parser::OrderCancelHandler h);
    void on_order_delete(Parser::OrderDeleteHandler h);
    void on_order_replace(Parser::OrderReplaceHandler h);
    void on_trade(Parser::TradeHandler h);
    void on_cross_trade(Parser::CrossTradeHandler h);
    void on_broken_trade(Parser::BrokenTradeHandler h);
    void on_noii(Parser::NOIIHandler h);

    // -----------------------------------------------------------------------
    // Replay a full ITCH file. Blocks until the file is fully processed.
    // file_path may be a .gz compressed file or a plain .itch file.
    // -----------------------------------------------------------------------
    ReplayStats replay(const std::string& file_path);

    // -----------------------------------------------------------------------
    // Access the auto-populated symbol directory.
    // StockDirectory messages are always processed to build the directory,
    // regardless of whether the user registers a stock_directory handler.
    // -----------------------------------------------------------------------
    const SymbolDirectory& symbol_dir() const noexcept { return symbol_dir_; }

    // -----------------------------------------------------------------------
    // Buffer size for file I/O (default: 4 MB, tune for throughput)
    // -----------------------------------------------------------------------
    void set_buffer_size(size_t bytes) noexcept { buffer_size_ = bytes; }

    // -----------------------------------------------------------------------
    // Optional: filter to process only messages for specific symbols.
    // If any filters are set, only messages for those locate codes are
    // dispatched. Add filters BEFORE calling replay().
    // -----------------------------------------------------------------------
    void add_symbol_filter(const std::string& symbol);
    void clear_symbol_filters() noexcept { symbol_filter_.clear(); }

private:
    Parser         parser_;
    SymbolDirectory symbol_dir_;
    size_t         buffer_size_ = 4 * 1024 * 1024;

    // Symbol filter: if non-empty, only these locate codes are dispatched.
    // Populated from symbol names after the symbol directory is built.
    std::unordered_map<std::string, bool> symbol_filter_names_;  // names
    std::unordered_map<uint16_t, bool>    symbol_filter_;         // locate codes

    uint64_t expected_seq_ = 1;  // MoldUDP64 gap detection

    void install_symbol_directory_handler();
    void process_packet(const uint8_t* data, size_t len, ReplayStats& stats);
};

} // namespace replay
} // namespace itch
