// include/analytics/trade_stats.hpp
// Trade size distribution, signed order flow, and price impact analytics.
//
// For each trade, records:
//   - Trade size (shares)
//   - Aggressor side ('B' buy-initiated, 'S' sell-initiated)
//   - Price relative to pre-trade mid (price impact in bps)
//   - Signed order flow: buy_volume - sell_volume
//
// Aggregated analytics:
//   - Trade size distribution
//   - Price impact by trade size bucket (should show ~sqrt relationship)
//   - Signed order flow over time (order flow imbalance)
//
// CSV output: timestamp_ns,side,shares,price,mid_price_x2,impact_bps,match_number

#pragma once

#include "book/book_builder.hpp"

#include <cstdint>
#include <vector>
#include <string>
#include <ostream>
#include <map>

namespace itch {
namespace analytics {

// ---------------------------------------------------------------------------
// TradeEvent: one recorded trade with all analytics fields
// ---------------------------------------------------------------------------
struct TradeEvent {
    uint64_t timestamp_ns;
    uint64_t match_number;
    char     side;          // 'B' or 'S' (aggressor side)
    uint32_t shares;
    int64_t  price;         // Execution price (fixed-point)
    int64_t  pre_trade_mid_x2;  // Pre-trade (bid + ask) in fixed-point
    double   impact_bps;    // (price - mid) / mid * 10000 in basis points
    int64_t  signed_flow;   // +shares if buy, -shares if sell
};

// ---------------------------------------------------------------------------
// TradeStats: accumulates trade events and computes aggregate statistics
// ---------------------------------------------------------------------------
class TradeStats {
public:
    explicit TradeStats(std::string symbol);

    // Record a trade from an OrderExecuted message
    void on_trade(const book::TradeRecord& trade);

    // Record a trade with explicit mid-price
    void record(uint64_t timestamp_ns, uint64_t match_number,
                char side, uint32_t shares, int64_t price,
                int64_t pre_trade_mid_x2);

    // -----------------------------------------------------------------------
    // Aggregate statistics
    // -----------------------------------------------------------------------

    size_t trade_count() const noexcept { return events_.size(); }

    // Total buy and sell volumes
    uint64_t buy_volume()  const noexcept { return buy_volume_; }
    uint64_t sell_volume() const noexcept { return sell_volume_; }
    uint64_t total_volume() const noexcept { return buy_volume_ + sell_volume_; }

    // Order flow imbalance: (buy - sell) / (buy + sell)
    double order_flow_imbalance() const noexcept;

    // Average trade size
    double avg_trade_size() const noexcept;

    // Average price impact across all trades (basis points)
    double avg_impact_bps() const noexcept;

    // Average price impact by trade size bucket
    // Returns: vector of (bucket_label, avg_impact_bps) pairs
    std::vector<std::pair<std::string, double>> impact_by_size_bucket() const;

    // -----------------------------------------------------------------------
    // CSV output
    // -----------------------------------------------------------------------
    static std::string csv_header();
    void write_csv(std::ostream& os) const;

    // Per-minute signed order flow (for order_flow.py)
    void write_flow_csv(std::ostream& os, uint64_t bucket_seconds = 60) const;

    const std::vector<TradeEvent>& events() const noexcept { return events_; }
    const std::string& symbol() const noexcept { return symbol_; }

private:
    std::string symbol_;
    std::vector<TradeEvent> events_;

    uint64_t buy_volume_  = 0;
    uint64_t sell_volume_ = 0;

    // Size buckets for price impact analysis
    // Boundaries: 1-100, 101-500, 501-2000, 2001-10000, 10001+
    static constexpr int N_BUCKETS = 5;
    static const uint32_t BUCKET_BOUNDS[N_BUCKETS + 1];
    static const char* BUCKET_LABELS[N_BUCKETS];
};

} // namespace analytics
} // namespace itch
