// include/book/book_snapshot.hpp
// Point-in-time book state capture.
//
// A BookSnapshot records the complete state of a limit order book at a
// specific timestamp. Useful for:
//   - Printing book state at a given time (book_snapshot tool)
//   - Feeding snapshots into analytics pipelines
//   - Debugging: capture pre/post state around specific events
//
// Snapshots are immutable value types — they can be stored, compared, and
// passed around without risk of modification.

#pragma once

#include "book_builder.hpp"

#include <vector>
#include <string>
#include <cstdint>
#include <optional>
#include <ostream>

namespace itch {
namespace book {

// ---------------------------------------------------------------------------
// BookSnapshot: immutable capture of book state at a point in time
// ---------------------------------------------------------------------------
struct BookSnapshot {
    uint64_t         timestamp_ns;      // Capture time (nanoseconds since midnight)
    std::string      symbol;            // Trimmed ASCII symbol
    uint16_t         stock_locate;

    std::vector<Level> bid_levels;     // Sorted best-bid-first
    std::vector<Level> ask_levels;     // Sorted best-ask-first

    int64_t  best_bid;                 // 0 if no bids
    int64_t  best_ask;                 // INT64_MAX if no asks
    int64_t  spread;                   // ask - bid, -1 if one side empty
    int64_t  mid_price_x2;             // (bid + ask), -1 if one side empty
    double   spread_bps;               // Spread in basis points

    uint64_t bid_total_shares;
    uint64_t ask_total_shares;
    size_t   bid_levels_count;
    size_t   ask_levels_count;
    size_t   total_orders;

    // -----------------------------------------------------------------------
    // Capture from a live BookBuilder
    // -----------------------------------------------------------------------
    static BookSnapshot capture(const BookBuilder& book,
                                uint64_t timestamp_ns,
                                int depth = 10);

    // -----------------------------------------------------------------------
    // Formatted output
    // -----------------------------------------------------------------------

    // Print a compact one-line summary
    std::string summary_line() const;

    // Print a full depth-of-book table (like a market data terminal)
    std::string format_book(int display_depth = 5) const;

    // Print in CSV format (header + row) for analytics output
    static std::string csv_header();
    std::string to_csv_row() const;

    // Write formatted book to an output stream
    void print(std::ostream& os, int display_depth = 5) const;
};

// ---------------------------------------------------------------------------
// SnapshotSeries: a time-ordered sequence of snapshots for one symbol.
// Used by depth_tracker to record periodic book state.
// ---------------------------------------------------------------------------
class SnapshotSeries {
public:
    // Append a snapshot (must be in ascending timestamp order)
    void push(BookSnapshot snap) { snapshots_.push_back(std::move(snap)); }

    size_t size() const noexcept { return snapshots_.size(); }
    bool empty()  const noexcept { return snapshots_.empty(); }

    const BookSnapshot& operator[](size_t i) const { return snapshots_[i]; }
    const BookSnapshot& back()  const { return snapshots_.back(); }
    const BookSnapshot& front() const { return snapshots_.front(); }

    // Find nearest snapshot to a given timestamp (binary search)
    const BookSnapshot* nearest(uint64_t target_ns) const noexcept;

    // Find the last snapshot before or at target_ns
    const BookSnapshot* at_or_before(uint64_t target_ns) const noexcept;

    // Iterators
    auto begin() const { return snapshots_.begin(); }
    auto end()   const { return snapshots_.end();   }

    // Write all snapshots as CSV
    void write_csv(std::ostream& os) const;

private:
    std::vector<BookSnapshot> snapshots_;
};

} // namespace book
} // namespace itch
