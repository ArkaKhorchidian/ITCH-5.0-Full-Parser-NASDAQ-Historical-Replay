// src/book/book_builder.cpp
// Full per-symbol limit order book reconstructed from ITCH events.
//
// INVARIANT: best_bid < best_ask at all times after any operation.
//   Asserted in debug builds after each operation.
//
// PRICE REPRESENTATION: all prices are int64_t in ITCH fixed-point units
//   (raw uint32 cast to int64; 4 implied decimal places).
//   NEVER convert to double internally. Float conversion only at output.
//
// ORDER MAP: every live order is tracked by order_ref_number.
//   Cancel/delete/replace messages reference orders by ref number only.
//   Without order_map_, the book would drift from NASDAQ ground truth
//   within minutes of the session start.

#include "book/book_builder.hpp"
#include "itch/fields.hpp"

#include <algorithm>
#include <cassert>
#include <stdexcept>
#include <climits>

namespace itch {
namespace book {

// ---------------------------------------------------------------------------
// Constructor
// ---------------------------------------------------------------------------
BookBuilder::BookBuilder(std::string symbol)
    : symbol_(std::move(symbol)) {
}

// ---------------------------------------------------------------------------
// reset: clear all state
// ---------------------------------------------------------------------------
void BookBuilder::reset() noexcept {
    order_map_.clear();
    bids_.clear();
    asks_.clear();
    trades_.clear();
    stats_ = Stats{};
}

// ---------------------------------------------------------------------------
// Internal: add_order_internal
// Inserts an order into the appropriate price level.
// The order is assumed to already be in order_map_ by the caller.
// ---------------------------------------------------------------------------
void BookBuilder::add_order_internal(const Order& order) {
    if (order.is_buy()) {
        bids_[order.price].push_back(order);
    } else {
        asks_[order.price].push_back(order);
    }
}

// ---------------------------------------------------------------------------
// Internal: remove_from_level
// Removes a specific order from its price level deque.
// Returns true if found and removed.
// Does NOT erase from order_map_ — callers handle that.
// ---------------------------------------------------------------------------
bool BookBuilder::remove_from_level(const Order& order) {
    if (order.is_buy()) {
        auto it = bids_.find(order.price);
        if (it == bids_.end()) return false;
        auto& q = it->second;
        for (auto qit = q.begin(); qit != q.end(); ++qit) {
            if (qit->order_ref_number == order.order_ref_number) {
                q.erase(qit);
                if (q.empty()) bids_.erase(it);
                return true;
            }
        }
    } else {
        auto it = asks_.find(order.price);
        if (it == asks_.end()) return false;
        auto& q = it->second;
        for (auto qit = q.begin(); qit != q.end(); ++qit) {
            if (qit->order_ref_number == order.order_ref_number) {
                q.erase(qit);
                if (q.empty()) asks_.erase(it);
                return true;
            }
        }
    }
    return false;
}

// ---------------------------------------------------------------------------
// Internal: record_trade
// ---------------------------------------------------------------------------
void BookBuilder::record_trade(uint64_t ts, uint64_t match, uint64_t ref,
                                char side, int64_t price, uint32_t shares) {
    TradeRecord t{};
    t.timestamp_ns     = ts;
    t.match_number     = match;
    t.order_ref_number = ref;
    t.side             = side;
    t.price            = price;
    t.shares           = shares;
    t.pre_trade_mid    = mid_price_x2();
    trades_.push_back(t);
    stats_.total_executed_volume += shares;
}

// ---------------------------------------------------------------------------
// Internal: validate_invariant
// Checks best_bid < best_ask. In debug builds, asserts (fast abort).
// In release builds, throws std::logic_error so the replay engine can
// log the event and continue rather than crashing silently.
// A crossed book is always an implementation bug — it must never be ignored.
// ---------------------------------------------------------------------------
void BookBuilder::validate_invariant() const {
    if (bids_.empty() || asks_.empty()) return;
    int64_t bb = best_bid();
    int64_t ba = best_ask();
    if (bb > 0 && ba < INT64_MAX && bb >= ba) {
#ifndef NDEBUG
        assert(false && "CROSSED BOOK DETECTED: best_bid >= best_ask");
#else
        throw std::logic_error(
            "CROSSED BOOK in " + symbol_ + ": bid=" + std::to_string(bb) +
            " >= ask=" + std::to_string(ba));
#endif
    }
}

// ---------------------------------------------------------------------------
// Section 4.10 — Add Order
// ---------------------------------------------------------------------------
bool BookBuilder::on_add_order(const ParsedAddOrder& msg) {
    if (order_map_.count(msg.order_ref_number)) {
        ++stats_.error_count;
        return false;  // Duplicate order ref number — should not happen
    }

    Order order{};
    order.order_ref_number = msg.order_ref_number;
    order.side             = msg.buy_sell;
    order.price            = static_cast<int64_t>(msg.price);
    order.shares           = msg.shares;
    order.timestamp_ns     = msg.timestamp_ns;

    order_map_[msg.order_ref_number] = order;
    add_order_internal(order);

    ++stats_.add_count;
    stats_.total_order_volume += msg.shares;

    validate_invariant();
    return true;
}

// ---------------------------------------------------------------------------
// Section 4.11 — Add Order with MPID
// (same book effect as AddOrder, MPID is metadata only)
// ---------------------------------------------------------------------------
bool BookBuilder::on_add_order_mpid(const ParsedAddOrderMPID& msg) {
    if (order_map_.count(msg.order_ref_number)) {
        ++stats_.error_count;
        return false;
    }

    Order order{};
    order.order_ref_number = msg.order_ref_number;
    order.side             = msg.buy_sell;
    order.price            = static_cast<int64_t>(msg.price);
    order.shares           = msg.shares;
    order.timestamp_ns     = msg.timestamp_ns;

    order_map_[msg.order_ref_number] = order;
    add_order_internal(order);

    ++stats_.add_count;
    stats_.total_order_volume += msg.shares;

    validate_invariant();
    return true;
}

// ---------------------------------------------------------------------------
// Section 4.12 — Order Executed (at limit price)
// Reduces the order quantity. Removes if fully executed.
// ---------------------------------------------------------------------------
bool BookBuilder::on_order_executed(const ParsedOrderExecuted& msg) {
    auto it = order_map_.find(msg.order_ref_number);
    if (it == order_map_.end()) {
        ++stats_.error_count;
        return false;
    }

    Order& order = it->second;
    char side = order.side;
    int64_t price = order.price;

    record_trade(msg.timestamp_ns, msg.match_number,
                 msg.order_ref_number, aggressor_side(side), price, msg.executed_shares);

    if (msg.executed_shares >= order.shares) {
        // Fully executed: remove from book
        remove_from_level(order);
        order_map_.erase(it);
    } else {
        // Partially executed: update quantity in price level
        // Find the order in its price level and update
        if (order.is_buy()) {
            auto lvl_it = bids_.find(price);
            if (lvl_it != bids_.end()) {
                for (auto& o : lvl_it->second) {
                    if (o.order_ref_number == msg.order_ref_number) {
                        o.shares -= msg.executed_shares;
                        break;
                    }
                }
            }
        } else {
            auto lvl_it = asks_.find(price);
            if (lvl_it != asks_.end()) {
                for (auto& o : lvl_it->second) {
                    if (o.order_ref_number == msg.order_ref_number) {
                        o.shares -= msg.executed_shares;
                        break;
                    }
                }
            }
        }
        order.shares -= msg.executed_shares;
    }

    ++stats_.execute_count;
    validate_invariant();
    return true;
}

// ---------------------------------------------------------------------------
// Section 4.13 — Order Executed with Price
// Same as OrderExecuted but the execution price differs from the limit price.
// Book update is the same (reduce/remove by ref number).
// ---------------------------------------------------------------------------
bool BookBuilder::on_order_executed_with_price(const ParsedOrderExecutedWithPrice& msg) {
    auto it = order_map_.find(msg.order_ref_number);
    if (it == order_map_.end()) {
        ++stats_.error_count;
        return false;
    }

    Order& order = it->second;
    char side = order.side;
    int64_t exec_price = static_cast<int64_t>(msg.execution_price);

    record_trade(msg.timestamp_ns, msg.match_number,
                 msg.order_ref_number, aggressor_side(side), exec_price, msg.executed_shares);

    if (msg.executed_shares >= order.shares) {
        remove_from_level(order);
        order_map_.erase(it);
    } else {
        if (order.is_buy()) {
            auto lvl_it = bids_.find(order.price);
            if (lvl_it != bids_.end()) {
                for (auto& o : lvl_it->second) {
                    if (o.order_ref_number == msg.order_ref_number) {
                        o.shares -= msg.executed_shares;
                        break;
                    }
                }
            }
        } else {
            auto lvl_it = asks_.find(order.price);
            if (lvl_it != asks_.end()) {
                for (auto& o : lvl_it->second) {
                    if (o.order_ref_number == msg.order_ref_number) {
                        o.shares -= msg.executed_shares;
                        break;
                    }
                }
            }
        }
        order.shares -= msg.executed_shares;
    }

    ++stats_.execute_count;
    validate_invariant();
    return true;
}

// ---------------------------------------------------------------------------
// Section 4.14 — Order Cancel (partial quantity reduction)
// Reduces visible quantity. The order remains in the book.
// ---------------------------------------------------------------------------
bool BookBuilder::on_order_cancel(const ParsedOrderCancel& msg) {
    auto it = order_map_.find(msg.order_ref_number);
    if (it == order_map_.end()) {
        ++stats_.error_count;
        return false;
    }

    Order& order = it->second;

    if (msg.cancelled_shares >= order.shares) {
        // Cancel more than remaining — treat as full delete
        remove_from_level(order);
        order_map_.erase(it);
    } else {
        // Partial: reduce quantity
        if (order.is_buy()) {
            auto lvl_it = bids_.find(order.price);
            if (lvl_it != bids_.end()) {
                for (auto& o : lvl_it->second) {
                    if (o.order_ref_number == msg.order_ref_number) {
                        o.shares -= msg.cancelled_shares;
                        break;
                    }
                }
            }
        } else {
            auto lvl_it = asks_.find(order.price);
            if (lvl_it != asks_.end()) {
                for (auto& o : lvl_it->second) {
                    if (o.order_ref_number == msg.order_ref_number) {
                        o.shares -= msg.cancelled_shares;
                        break;
                    }
                }
            }
        }
        order.shares -= msg.cancelled_shares;
    }

    ++stats_.cancel_count;
    validate_invariant();
    return true;
}

// ---------------------------------------------------------------------------
// Section 4.15 — Order Delete (full cancellation)
// ---------------------------------------------------------------------------
bool BookBuilder::on_order_delete(const ParsedOrderDelete& msg) {
    auto it = order_map_.find(msg.order_ref_number);
    if (it == order_map_.end()) {
        ++stats_.error_count;
        return false;
    }

    remove_from_level(it->second);
    order_map_.erase(it);

    ++stats_.delete_count;
    validate_invariant();
    return true;
}

// ---------------------------------------------------------------------------
// Section 4.16 — Order Replace (cancel + re-add at new price/quantity)
// The original order is removed; a new order is inserted.
// The new order inherits the side from the original order.
// ---------------------------------------------------------------------------
bool BookBuilder::on_order_replace(const ParsedOrderReplace& msg) {
    auto it = order_map_.find(msg.original_order_ref_number);
    if (it == order_map_.end()) {
        ++stats_.error_count;
        return false;
    }

    // Check for duplicate new ref number
    if (order_map_.count(msg.new_order_ref_number)) {
        ++stats_.error_count;
        return false;
    }

    const Order& old_order = it->second;
    char side = old_order.side;

    // Remove old order from price level
    remove_from_level(old_order);
    order_map_.erase(it);

    // Create new order
    Order new_order{};
    new_order.order_ref_number = msg.new_order_ref_number;
    new_order.side             = side;
    new_order.price            = static_cast<int64_t>(msg.price);
    new_order.shares           = msg.shares;
    new_order.timestamp_ns     = msg.timestamp_ns;

    order_map_[msg.new_order_ref_number] = new_order;
    add_order_internal(new_order);

    ++stats_.replace_count;
    // Replace counts as a new order arrival
    stats_.total_order_volume += msg.shares;
    validate_invariant();
    return true;
}

// ---------------------------------------------------------------------------
// Book state queries
// ---------------------------------------------------------------------------

int64_t BookBuilder::best_bid() const noexcept {
    if (bids_.empty()) return 0;
    return bids_.begin()->first;
}

int64_t BookBuilder::best_ask() const noexcept {
    if (asks_.empty()) return INT64_MAX;
    return asks_.begin()->first;
}

int64_t BookBuilder::spread() const noexcept {
    if (bids_.empty() || asks_.empty()) return -1;
    return best_ask() - best_bid();
}

int64_t BookBuilder::mid_price_x2() const noexcept {
    if (bids_.empty() || asks_.empty()) return -1;
    return best_bid() + best_ask();  // = 2 * mid (avoids rounding)
}

double BookBuilder::spread_bps() const noexcept {
    int64_t bb = best_bid();
    int64_t ba = best_ask();
    if (bb <= 0 || ba <= 0 || ba == INT64_MAX) return -1.0;
    return price::spread_bps(bb, ba);
}

bool BookBuilder::has_two_sided_quote() const noexcept {
    return !bids_.empty() && !asks_.empty();
}

std::vector<Level> BookBuilder::bids(int depth) const {
    std::vector<Level> result;
    result.reserve(std::min(depth, static_cast<int>(bids_.size())));
    int count = 0;
    for (const auto& [price, orders] : bids_) {
        if (count >= depth) break;
        Level lv{};
        lv.price       = price;
        lv.order_count = static_cast<uint32_t>(orders.size());
        lv.qty         = 0;
        for (const auto& o : orders) lv.qty += o.shares;
        result.push_back(lv);
        ++count;
    }
    return result;
}

std::vector<Level> BookBuilder::asks(int depth) const {
    std::vector<Level> result;
    result.reserve(std::min(depth, static_cast<int>(asks_.size())));
    int count = 0;
    for (const auto& [price, orders] : asks_) {
        if (count >= depth) break;
        Level lv{};
        lv.price       = price;
        lv.order_count = static_cast<uint32_t>(orders.size());
        lv.qty         = 0;
        for (const auto& o : orders) lv.qty += o.shares;
        result.push_back(lv);
        ++count;
    }
    return result;
}

uint64_t BookBuilder::total_bid_shares() const noexcept {
    uint64_t total = 0;
    for (const auto& [p, orders] : bids_) {
        for (const auto& o : orders) total += o.shares;
    }
    return total;
}

uint64_t BookBuilder::total_ask_shares() const noexcept {
    uint64_t total = 0;
    for (const auto& [p, orders] : asks_) {
        for (const auto& o : orders) total += o.shares;
    }
    return total;
}

const Order* BookBuilder::find_order(uint64_t order_ref) const noexcept {
    auto it = order_map_.find(order_ref);
    if (it == order_map_.end()) return nullptr;
    return &it->second;
}

double BookBuilder::toi_ratio() const noexcept {
    if (stats_.total_order_volume == 0) return 0.0;
    return static_cast<double>(stats_.total_executed_volume) /
           static_cast<double>(stats_.total_order_volume);
}

} // namespace book
} // namespace itch
