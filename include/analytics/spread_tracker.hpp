// include/analytics/spread_tracker.hpp
// Bid-ask spread distribution and intraday spread curve tracker.
//
// Records the best bid/ask at:
//   1. Every executed trade (transaction-time spread)
//   2. Fixed time intervals (e.g., every 1 second for intraday curve)
//
// Output CSV format: timestamp_ns,bid,ask,spread_bps,mid_price
//
// Analytics computed:
//   - Time-weighted average spread (TWA spread)
//   - Spread distribution histogram
//   - Intraday spread curve (U-shaped expected: wide open, narrow midday)
//
// Reference: Market microstructure literature; standard NBBO spread computation.

#pragma once

#include "book/book_builder.hpp"

#include <cstdint>
#include <vector>
#include <string>
#include <ostream>
#include <limits>

namespace itch {
namespace analytics {

// ---------------------------------------------------------------------------
// SpreadObservation: a single spread measurement
// ---------------------------------------------------------------------------
struct SpreadObservation {
    uint64_t timestamp_ns;  // Nanoseconds since midnight
    int64_t  bid;           // Best bid (fixed-point)
    int64_t  ask;           // Best ask (fixed-point)
    double   spread_bps;    // Spread in basis points
    int64_t  mid_price_x2;  // (bid + ask), to avoid rounding
};

// ---------------------------------------------------------------------------
// SpreadTracker: accumulates spread observations and computes statistics.
// ---------------------------------------------------------------------------
class SpreadTracker {
public:
    // interval_ns: periodic snapshot interval (default 1 second)
    explicit SpreadTracker(std::string symbol,
                           uint64_t interval_ns = 1'000'000'000ULL);

    // Record a spread observation from a trade event
    void on_trade(uint64_t timestamp_ns,
                  int64_t bid, int64_t ask);

    // Record a periodic snapshot (call from a timer or per-second bucket)
    void on_tick(uint64_t timestamp_ns,
                 int64_t bid, int64_t ask);

    // Called with the current book state; auto-decides trade vs tick
    void update(uint64_t timestamp_ns, int64_t bid, int64_t ask,
                bool is_trade = false);

    // -----------------------------------------------------------------------
    // Computed statistics
    // -----------------------------------------------------------------------

    // Time-weighted average spread in basis points
    // (weighted by time duration of each observation)
    double time_weighted_avg_spread_bps() const noexcept;

    // Simple average spread in basis points
    double avg_spread_bps() const noexcept;

    // Minimum/maximum spread observed
    double min_spread_bps() const noexcept { return min_spread_bps_; }
    double max_spread_bps() const noexcept { return max_spread_bps_; }

    // Observations count
    size_t observation_count() const noexcept { return observations_.size(); }

    const std::vector<SpreadObservation>& observations() const noexcept {
        return observations_;
    }

    // -----------------------------------------------------------------------
    // CSV output
    // -----------------------------------------------------------------------
    static std::string csv_header();
    void write_csv(std::ostream& os) const;

    // Per-minute aggregated spread (for intraday curve)
    void write_intraday_csv(std::ostream& os, uint64_t bucket_seconds = 60) const;

    const std::string& symbol() const noexcept { return symbol_; }

private:
    std::string symbol_;
    uint64_t    interval_ns_;
    uint64_t    last_tick_ns_ = 0;

    std::vector<SpreadObservation> observations_;

    double min_spread_bps_ = std::numeric_limits<double>::max();
    double max_spread_bps_ = 0.0;

    void record(uint64_t ts, int64_t bid, int64_t ask);
};

} // namespace analytics
} // namespace itch
