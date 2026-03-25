// include/analytics/depth_tracker.hpp
// Queue depth at each price level over time.
//
// Records snapshots of the top N price levels at fixed time intervals.
// Output enables:
//   - Depth heatmap: x=time, y=price level (relative to mid), color=qty
//   - Analysis of liquidity migration throughout the trading day
//   - Detection of spoofing patterns (large orders that appear/disappear)
//
// CSV output format:
//   timestamp_ns,mid_price,level,side,price_offset_bps,qty,order_count

#pragma once

#include "book/book_builder.hpp"
#include "book/book_snapshot.hpp"

#include <cstdint>
#include <vector>
#include <string>
#include <ostream>

namespace itch {
namespace analytics {

// ---------------------------------------------------------------------------
// DepthRow: one row of the depth CSV output
// ---------------------------------------------------------------------------
struct DepthRow {
    uint64_t timestamp_ns;
    int64_t  mid_price_x2;   // (bid + ask) in fixed-point units
    int      level;          // 1 = best, 2 = second best, etc.
    char     side;           // 'B' = bid, 'S' = ask
    double   price_offset_bps;  // Price offset from mid in basis points
    uint64_t qty;
    uint32_t order_count;
};

// ---------------------------------------------------------------------------
// DepthTracker: periodic snapshots of book depth
// ---------------------------------------------------------------------------
class DepthTracker {
public:
    // interval_ns: how often to take a depth snapshot (default 5 seconds)
    // levels: number of price levels to record per side (default 5)
    explicit DepthTracker(std::string symbol,
                          uint64_t interval_ns = 5'000'000'000ULL,
                          int      levels      = 5);

    // Call after each book update; decides whether to snapshot based on interval
    void update(uint64_t timestamp_ns, const book::BookBuilder& book);

    // Force a snapshot immediately
    void snapshot(uint64_t timestamp_ns, const book::BookBuilder& book);

    // -----------------------------------------------------------------------
    // Output
    // -----------------------------------------------------------------------
    static std::string csv_header();
    void write_csv(std::ostream& os) const;

    size_t snapshot_count() const noexcept { return rows_.size() / (2 * levels_); }
    size_t row_count()      const noexcept { return rows_.size(); }

    const std::string& symbol() const noexcept { return symbol_; }

private:
    std::string symbol_;
    uint64_t    interval_ns_;
    int         levels_;
    uint64_t    last_snapshot_ns_ = 0;

    std::vector<DepthRow> rows_;

    void record_snapshot(uint64_t ts, const book::BookBuilder& book);
};

} // namespace analytics
} // namespace itch
