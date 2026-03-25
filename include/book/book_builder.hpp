// include/book/book_builder.hpp
// Full per-symbol order book reconstructed from ITCH 5.0 events.
//
// The BookBuilder is the core of the LOB reconstruction pipeline. It
// consumes the sequence of ITCH order events and maintains a live limit
// order book with price-time priority.
//
// INVARIANT: best_bid() < best_ask() at all times.
//   A crossed book (bid >= ask) indicates a bug. Assertions fire in debug
//   builds after every operation that touches the book.
//
// Data structures:
//   order_map_: unordered_map<uint64_t, Order>
//     Maps order_ref_number → Order. Required because cancel/delete/replace
//     messages identify orders by reference number, not by price or side.
//     Without this map, the book drifts from ground truth within minutes.
//
//   bids_: map<int64_t, deque<Order>, greater<int64_t>>
//     Price levels sorted descending (best bid first).
//
//   asks_: map<int64_t, deque<Order>, less<int64_t>>
//     Price levels sorted ascending (best ask first).
//
// Price representation: all prices stored as int64_t in ITCH fixed-point
// units (4 decimal places). NEVER convert to float internally.
//
// Reference: NASDAQ TotalView-ITCH 5.0 Specification, Sections 4.10-4.16

#pragma once

#include "itch/parser.hpp"
#include "itch/fields.hpp"

#include <cstdint>
#include <map>
#include <deque>
#include <unordered_map>
#include <vector>
#include <cassert>
#include <stdexcept>
#include <string>
#include <optional>

namespace itch {
namespace book {

// ---------------------------------------------------------------------------
// Order: a single resting limit order entry in the book
// ---------------------------------------------------------------------------
struct Order {
    uint64_t order_ref_number;  // ITCH unique reference
    char     side;              // 'B' = buy, 'S' = sell
    int64_t  price;             // Fixed-point price (int64 to handle signed math)
    uint32_t shares;            // Current visible quantity
    uint64_t timestamp_ns;      // Time of last modification

    bool is_buy()  const noexcept { return side == 'B'; }
    bool is_sell() const noexcept { return side == 'S'; }
};

// ---------------------------------------------------------------------------
// Level: aggregated view of a single price level
// ---------------------------------------------------------------------------
struct Level {
    int64_t  price;        // Fixed-point price
    uint64_t qty;          // Total shares at this level
    uint32_t order_count;  // Number of distinct orders

    // Display price: price / 10000.0
    double price_as_double() const noexcept {
        return static_cast<double>(price) / 10000.0;
    }
};

// ---------------------------------------------------------------------------
// TradeRecord: recorded execution for analytics use
// ---------------------------------------------------------------------------
struct TradeRecord {
    uint64_t timestamp_ns;
    uint64_t match_number;
    uint64_t order_ref_number;
    char     side;           // Aggressor side inferred from order book
    int64_t  price;          // Execution price (fixed-point)
    uint32_t shares;
    int64_t  pre_trade_mid;  // Mid-price just before the trade
};

// ---------------------------------------------------------------------------
// BookBuilder: maintains a full limit order book for one symbol.
// ---------------------------------------------------------------------------
class BookBuilder {
public:
    explicit BookBuilder(std::string symbol = "");

    // -----------------------------------------------------------------------
    // Message handlers — call these from your ReplayEngine callbacks.
    // Each handler returns false and records the error if the message is
    // invalid (e.g., references an unknown order_ref_number).
    // -----------------------------------------------------------------------

    // Section 4.10-4.11: New resting order
    bool on_add_order(const ParsedAddOrder& msg);
    bool on_add_order_mpid(const ParsedAddOrderMPID& msg);

    // Section 4.12: Execution at limit price
    bool on_order_executed(const ParsedOrderExecuted& msg);

    // Section 4.13: Execution at a different price
    bool on_order_executed_with_price(const ParsedOrderExecutedWithPrice& msg);

    // Section 4.14: Partial cancel (reduce quantity)
    bool on_order_cancel(const ParsedOrderCancel& msg);

    // Section 4.15: Full cancel (remove order entirely)
    bool on_order_delete(const ParsedOrderDelete& msg);

    // Section 4.16: Cancel + re-add at new price/quantity
    bool on_order_replace(const ParsedOrderReplace& msg);

    // -----------------------------------------------------------------------
    // Book state queries
    // -----------------------------------------------------------------------

    // Best bid price in fixed-point units. Returns 0 if no bids.
    int64_t best_bid() const noexcept;

    // Best ask price in fixed-point units. Returns INT64_MAX if no asks.
    int64_t best_ask() const noexcept;

    // Spread in fixed-point units (ask - bid). Returns -1 if one side empty.
    int64_t spread() const noexcept;

    // Mid-price in fixed-point units * 2 (avoids rounding).
    // Returns 2 * (bid + ask) / 2 = bid + ask.
    int64_t mid_price_x2() const noexcept;

    // Spread in basis points (floating point, for output only).
    double spread_bps() const noexcept;

    // True if both bid and ask sides are non-empty
    bool has_two_sided_quote() const noexcept;

    // Depth snapshot: top-N price levels (sorted best first)
    std::vector<Level> bids(int depth = 10) const;
    std::vector<Level> asks(int depth = 10) const;

    // Total shares on each side
    uint64_t total_bid_shares() const noexcept;
    uint64_t total_ask_shares() const noexcept;

    // Number of price levels
    size_t bid_level_count() const noexcept { return bids_.size(); }
    size_t ask_level_count() const noexcept { return asks_.size(); }

    // Look up an individual order by reference number
    const Order* find_order(uint64_t order_ref) const noexcept;

    // Number of orders tracked in order_map_
    size_t order_count() const noexcept { return order_map_.size(); }

    // -----------------------------------------------------------------------
    // Trade history access
    // -----------------------------------------------------------------------
    const std::vector<TradeRecord>& trades() const noexcept { return trades_; }

    // -----------------------------------------------------------------------
    // Statistics and diagnostics
    // -----------------------------------------------------------------------
    const std::string& symbol() const noexcept { return symbol_; }

    uint64_t add_count()     const noexcept { return stats_.add_count; }
    uint64_t execute_count() const noexcept { return stats_.execute_count; }
    uint64_t cancel_count()  const noexcept { return stats_.cancel_count; }
    uint64_t delete_count()  const noexcept { return stats_.delete_count; }
    uint64_t replace_count() const noexcept { return stats_.replace_count; }
    uint64_t error_count()   const noexcept { return stats_.error_count; }

    // Total order flow volume: sum of all order shares added
    uint64_t total_order_volume() const noexcept { return stats_.total_order_volume; }
    uint64_t total_executed_volume() const noexcept { return stats_.total_executed_volume; }

    // Trade-to-Order ratio: executed / total_ordered
    double toi_ratio() const noexcept;

    // Reset the book to empty state
    void reset() noexcept;

private:
    using BidMap = std::map<int64_t, std::deque<Order>, std::greater<int64_t>>;
    using AskMap = std::map<int64_t, std::deque<Order>, std::less<int64_t>>;

    std::string symbol_;

    // Primary lookup: order_ref_number → Order
    // CRITICAL: without this map, cancel/delete/replace cannot locate orders.
    std::unordered_map<uint64_t, Order> order_map_;

    // Price level maps
    BidMap bids_;
    AskMap asks_;

    // Trade history
    std::vector<TradeRecord> trades_;

    // Statistics
    struct Stats {
        uint64_t add_count     = 0;
        uint64_t execute_count = 0;
        uint64_t cancel_count  = 0;
        uint64_t delete_count  = 0;
        uint64_t replace_count = 0;
        uint64_t error_count   = 0;
        uint64_t total_order_volume    = 0;
        uint64_t total_executed_volume = 0;
    } stats_;

    // -----------------------------------------------------------------------
    // Internal helpers
    // -----------------------------------------------------------------------

    // Add a new order to the book
    void add_order_internal(const Order& order);

    // Remove an order from its price level (does NOT erase from order_map_)
    // Returns true if found and removed.
    bool remove_from_level(const Order& order);

    // Execute `shares` against an order. Removes if fully executed.
    // Returns the execution price.
    int64_t execute_shares(Order& order, uint32_t shares);

    // Validate book invariant: best_bid < best_ask
    // Only fires in debug builds (NDEBUG not defined).
    void validate_invariant() const;

    // Record a trade
    void record_trade(uint64_t ts, uint64_t match, uint64_t ref,
                      char side, int64_t price, uint32_t shares);
};

} // namespace book
} // namespace itch
