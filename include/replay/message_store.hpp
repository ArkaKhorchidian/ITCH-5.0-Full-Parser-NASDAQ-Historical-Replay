// include/replay/message_store.hpp
// Optional message store: records ITCH messages for random-access replay.
//
// This allows seeking to arbitrary timestamps within a trading day without
// re-reading from the beginning of the file. Useful for:
//   - book_snapshot tool (print book state at a given time)
//   - debugging: replay a subset of messages
//   - research: extract messages around news events
//
// The store uses a type-tagged union to avoid per-message allocation.
// Trade-off: high memory usage for a full day (can be GBs).
// For full-day analytics, prefer streaming replay without storing messages.

#pragma once

#include "itch/parser.hpp"

#include <cstdint>
#include <variant>
#include <vector>
#include <optional>
#include <algorithm>
#include <functional>

namespace itch {
namespace replay {

// ---------------------------------------------------------------------------
// StoredMessage: type-tagged union of all parsed message types.
// The timestamp_ns field enables binary search for time-based access.
// ---------------------------------------------------------------------------
using StoredMessage = std::variant<
    ParsedSystemEvent,
    ParsedStockDirectory,
    ParsedStockTradingAction,
    ParsedRegSHORestriction,
    ParsedAddOrder,
    ParsedAddOrderMPID,
    ParsedOrderExecuted,
    ParsedOrderExecutedWithPrice,
    ParsedOrderCancel,
    ParsedOrderDelete,
    ParsedOrderReplace,
    ParsedTrade,
    ParsedCrossTrade,
    ParsedBrokenTrade,
    ParsedNOII
>;

// Extract timestamp from any StoredMessage variant
inline uint64_t get_timestamp(const StoredMessage& msg) noexcept {
    return std::visit([](const auto& m) -> uint64_t {
        return m.timestamp_ns;
    }, msg);
}

// Extract stock_locate from any StoredMessage variant
inline uint16_t get_locate(const StoredMessage& msg) noexcept {
    return std::visit([](const auto& m) -> uint16_t {
        return m.stock_locate;
    }, msg);
}

// ---------------------------------------------------------------------------
// MessageStore: append-only store with timestamp-indexed access.
// ---------------------------------------------------------------------------
class MessageStore {
public:
    // Preallocate for N messages (optional performance optimization)
    explicit MessageStore(size_t reserve_count = 0) {
        if (reserve_count > 0) messages_.reserve(reserve_count);
    }

    // Append a parsed message to the store
    void push(StoredMessage msg) {
        messages_.push_back(std::move(msg));
    }

    // Convenience: create a Parser that stores all messages into this store.
    // Returns a configured Parser; caller must run replay with it.
    Parser make_storing_parser();

    // Number of stored messages
    size_t size() const noexcept { return messages_.size(); }
    bool empty() const noexcept  { return messages_.empty(); }

    // Access by index
    const StoredMessage& operator[](size_t i) const { return messages_[i]; }

    // ---------------------------------------------------------------------------
    // Time-based access — requires that messages were appended in timestamp order
    // (which is guaranteed by the ITCH replay stream).
    // ---------------------------------------------------------------------------

    // Returns the index of the first message with timestamp >= target_ns.
    // Returns size() if no such message exists.
    size_t lower_bound_ns(uint64_t target_ns) const noexcept;

    // Replay messages in [from_ns, to_ns] range to a handler.
    // Handler signature: void(const StoredMessage&)
    template<typename Handler>
    void replay_range(uint64_t from_ns, uint64_t to_ns, Handler&& handler) const {
        size_t start = lower_bound_ns(from_ns);
        for (size_t i = start; i < messages_.size(); ++i) {
            uint64_t ts = get_timestamp(messages_[i]);
            if (ts > to_ns) break;
            handler(messages_[i]);
        }
    }

    // Replay all messages for a given locate code to a handler.
    template<typename Handler>
    void replay_symbol(uint16_t locate, Handler&& handler) const {
        for (const auto& msg : messages_) {
            if (get_locate(msg) == locate) {
                handler(msg);
            }
        }
    }

    // Replay all messages of a specific type (useful for debugging)
    template<typename MsgType, typename Handler>
    void replay_typed(Handler&& handler) const {
        for (const auto& msg : messages_) {
            if (const auto* p = std::get_if<MsgType>(&msg)) {
                handler(*p);
            }
        }
    }

    // Clear all stored messages
    void clear() noexcept { messages_.clear(); }

    // Estimated memory usage in bytes
    size_t memory_bytes() const noexcept {
        return messages_.size() * sizeof(StoredMessage);
    }

    // Iterators
    auto begin() const { return messages_.begin(); }
    auto end()   const { return messages_.end();   }

private:
    std::vector<StoredMessage> messages_;
};

// ---------------------------------------------------------------------------
// Inline implementation
// ---------------------------------------------------------------------------
inline size_t MessageStore::lower_bound_ns(uint64_t target_ns) const noexcept {
    // Binary search by timestamp
    size_t lo = 0, hi = messages_.size();
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (get_timestamp(messages_[mid]) < target_ns) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo;
}

inline Parser MessageStore::make_storing_parser() {
    Parser p;
    // Lambda captures this by pointer — ensure MessageStore outlives the Parser
    p.on_system_event([this](const ParsedSystemEvent& m)    { push(m); });
    p.on_stock_directory([this](const ParsedStockDirectory& m){ push(m); });
    p.on_stock_trading_action([this](const ParsedStockTradingAction& m){ push(m); });
    p.on_reg_sho_restriction([this](const ParsedRegSHORestriction& m){ push(m); });
    p.on_add_order([this](const ParsedAddOrder& m)          { push(m); });
    p.on_add_order_mpid([this](const ParsedAddOrderMPID& m) { push(m); });
    p.on_order_executed([this](const ParsedOrderExecuted& m){ push(m); });
    p.on_order_executed_with_price([this](const ParsedOrderExecutedWithPrice& m){ push(m); });
    p.on_order_cancel([this](const ParsedOrderCancel& m)    { push(m); });
    p.on_order_delete([this](const ParsedOrderDelete& m)    { push(m); });
    p.on_order_replace([this](const ParsedOrderReplace& m)  { push(m); });
    p.on_trade([this](const ParsedTrade& m)                 { push(m); });
    p.on_cross_trade([this](const ParsedCrossTrade& m)      { push(m); });
    p.on_broken_trade([this](const ParsedBrokenTrade& m)    { push(m); });
    p.on_noii([this](const ParsedNOII& m)                   { push(m); });
    return p;
}

} // namespace replay
} // namespace itch
