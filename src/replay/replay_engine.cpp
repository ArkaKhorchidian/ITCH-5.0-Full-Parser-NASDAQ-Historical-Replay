// src/replay/replay_engine.cpp
// Full-day ITCH file replay engine.
//
// Pipeline:
//   FileReader (I/O + decompression)
//     → PacketReader (NASDAQ BinaryFILE or MoldUDP64 framing, auto-detected)
//       → Parser (message dispatch + byte-order conversion)
//         → User callbacks (book building, analytics, etc.)
//
// Performance:
//   The hot path avoids all allocation. Every message is parsed into
//   a stack-allocated struct and dispatched via direct function call.
//   On a modern laptop with NVMe storage, throughput exceeds 5M msg/sec.

#include "replay/replay_engine.hpp"
#include "itch/moldudp64.hpp"

#include <chrono>
#include <iostream>
#include <cstring>
#include <algorithm>

namespace itch {
namespace replay {

ReplayEngine::ReplayEngine() {
    install_symbol_directory_handler();
}

// ---------------------------------------------------------------------------
// install_symbol_directory_handler: always process StockDirectory messages
// to build the symbol directory, regardless of user-registered handlers.
// ---------------------------------------------------------------------------
void ReplayEngine::install_symbol_directory_handler() {
    parser_.on_stock_directory([this](const ParsedStockDirectory& msg) {
        // Build the symbol directory from StockDirectory messages
        symbol_dir_.add(msg.stock_locate,
                        std::string_view(msg.stock, strnlen(msg.stock, 8)),
                        msg.market_category,
                        msg.financial_status,
                        msg.round_lot_size,
                        msg.issue_classification,
                        msg.authenticity);

        // Resolve any pending symbol name filters to locate codes
        auto it = symbol_filter_names_.find(std::string(msg.stock, strnlen(msg.stock, 8)));
        if (it != symbol_filter_names_.end()) {
            symbol_filter_[msg.stock_locate] = true;
        }
    });
}

// ---------------------------------------------------------------------------
// Handler registration: forward to parser_
// ---------------------------------------------------------------------------
void ReplayEngine::on_system_event(Parser::SystemEventHandler h) {
    parser_.on_system_event(std::move(h));
}
void ReplayEngine::on_stock_directory(Parser::StockDirectoryHandler h) {
    // Chain user handler with the internal symbol_dir_ builder.
    // We re-install a combined lambda that updates the directory AND calls user handler.
    parser_.on_stock_directory([h = std::move(h), this](const ParsedStockDirectory& msg) {
        // Update symbol directory (same logic as install_symbol_directory_handler)
        symbol_dir_.add(msg.stock_locate,
                        std::string_view(msg.stock, strnlen(msg.stock, 8)),
                        msg.market_category, msg.financial_status,
                        msg.round_lot_size, msg.issue_classification, msg.authenticity);
        auto it = symbol_filter_names_.find(std::string(msg.stock, strnlen(msg.stock, 8)));
        if (it != symbol_filter_names_.end()) {
            symbol_filter_[msg.stock_locate] = true;
        }
        // Call user handler
        h(msg);
    });
}
void ReplayEngine::on_stock_trading_action(Parser::StockTradingActionHandler h) {
    parser_.on_stock_trading_action(std::move(h));
}
void ReplayEngine::on_reg_sho_restriction(Parser::RegSHORestrictionHandler h) {
    parser_.on_reg_sho_restriction(std::move(h));
}
void ReplayEngine::on_add_order(Parser::AddOrderHandler h) {
    parser_.on_add_order(std::move(h));
}
void ReplayEngine::on_add_order_mpid(Parser::AddOrderMPIDHandler h) {
    parser_.on_add_order_mpid(std::move(h));
}
void ReplayEngine::on_order_executed(Parser::OrderExecutedHandler h) {
    parser_.on_order_executed(std::move(h));
}
void ReplayEngine::on_order_executed_with_price(Parser::OrderExecutedWithPriceHandler h) {
    parser_.on_order_executed_with_price(std::move(h));
}
void ReplayEngine::on_order_cancel(Parser::OrderCancelHandler h) {
    parser_.on_order_cancel(std::move(h));
}
void ReplayEngine::on_order_delete(Parser::OrderDeleteHandler h) {
    parser_.on_order_delete(std::move(h));
}
void ReplayEngine::on_order_replace(Parser::OrderReplaceHandler h) {
    parser_.on_order_replace(std::move(h));
}
void ReplayEngine::on_trade(Parser::TradeHandler h) {
    parser_.on_trade(std::move(h));
}
void ReplayEngine::on_cross_trade(Parser::CrossTradeHandler h) {
    parser_.on_cross_trade(std::move(h));
}
void ReplayEngine::on_broken_trade(Parser::BrokenTradeHandler h) {
    parser_.on_broken_trade(std::move(h));
}
void ReplayEngine::on_noii(Parser::NOIIHandler h) {
    parser_.on_noii(std::move(h));
}

void ReplayEngine::add_symbol_filter(const std::string& symbol) {
    symbol_filter_names_[symbol] = true;
    // Also try to resolve immediately if symbol_dir_ is already populated
    uint16_t locate = symbol_dir_.locate(symbol);
    if (locate != 0) {
        symbol_filter_[locate] = true;
    }
}

// ---------------------------------------------------------------------------
// process_packet: parse one MoldUDP64 packet and dispatch all its messages
// ---------------------------------------------------------------------------
void ReplayEngine::process_packet(const uint8_t* data, size_t len,
                                   ReplayStats& stats) {
    using namespace moldudp64;

    ParsedHeader hdr;
    if (!parse_header(data, len, hdr)) return;

    // Gap / duplicate detection. Messages whose sequence numbers were
    // already processed (retransmissions, A/B feed merges) are skipped, and
    // the expected sequence number never moves backwards.
    uint64_t skip = 0;
    if (stats.total_packets > 0) {
        uint64_t gap = detect_gap(expected_seq_, hdr);
        if (gap > 0) {
            ++stats.gap_count;
        }
        if (hdr.message_count > 0 && hdr.sequence_number < expected_seq_) {
            skip = std::min<uint64_t>(expected_seq_ - hdr.sequence_number,
                                      hdr.message_count);
        }
    }
    if (stats.total_packets == 0 || next_sequence(hdr) > expected_seq_) {
        expected_seq_ = next_sequence(hdr);
    }

    // Heartbeat
    if (hdr.message_count == 0) {
        ++stats.total_packets;
        return;
    }

    ++stats.total_packets;
    stats.total_bytes += len;

    // Iterate messages within this packet
    MessageIterator it(data + HEADER_SIZE, data + len, hdr.message_count);
    while (it.has_next()) {
        auto [msg_data, msg_len] = it.next();
        if (!msg_data) break;
        if (skip > 0) {
            --skip;
            ++stats.duplicate_messages;
            continue;
        }
        parser_.parse_message(msg_data, msg_len);
        ++stats.total_messages;
    }
}

// ---------------------------------------------------------------------------
// replay: main entry point — replay a complete ITCH file
// ---------------------------------------------------------------------------
ReplayStats ReplayEngine::replay(const std::string& file_path) {
    ReplayStats stats{};
    parser_.reset_stats();
    expected_seq_ = 1;

    FileReader reader(file_path);
    if (!reader.open()) {
        throw std::runtime_error("Failed to open ITCH file: " + file_path);
    }

    PacketReader pkt_reader(reader, buffer_size_);

    auto t_start = std::chrono::steady_clock::now();

    if (pkt_reader.detect_format() == PacketReader::Format::BinaryFile) {
        // NASDAQ historical file: length-prefixed messages, no MoldUDP64
        // packet headers (and therefore no sequence numbers to gap-check).
        pkt_reader.read_messages([this, &stats](const uint8_t* msg, uint16_t len) {
            parser_.parse_message(msg, len);
            ++stats.total_messages;
        });
    } else {
        pkt_reader.read_all([this, &stats](const uint8_t* data, size_t len) {
            process_packet(data, len, stats);
        });
    }

    auto t_end = std::chrono::steady_clock::now();

    stats.elapsed_seconds = std::chrono::duration<double>(t_end - t_start).count();
    stats.total_bytes     = reader.bytes_read();
    stats.parse_stats     = parser_.stats();

    if (stats.elapsed_seconds > 0) {
        stats.throughput_mps  = static_cast<double>(stats.total_messages)
                                / stats.elapsed_seconds / 1e6;
        stats.throughput_mbps = static_cast<double>(stats.total_bytes)
                                / stats.elapsed_seconds / 1e6;
    }

    return stats;
}

} // namespace replay
} // namespace itch
