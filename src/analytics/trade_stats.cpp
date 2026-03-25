// src/analytics/trade_stats.cpp
// Trade statistics and price impact analytics.

#include "analytics/trade_stats.hpp"
#include "itch/fields.hpp"
#include "util/timestamp.hpp"

#include <sstream>
#include <iomanip>
#include <algorithm>
#include <numeric>
#include <cmath>
#include <map>

namespace itch {
namespace analytics {

// ---------------------------------------------------------------------------
// Size bucket definitions
// ---------------------------------------------------------------------------
const uint32_t TradeStats::BUCKET_BOUNDS[N_BUCKETS + 1] = {
    1, 100, 500, 2000, 10000, UINT32_MAX
};

const char* TradeStats::BUCKET_LABELS[N_BUCKETS] = {
    "1-99", "100-499", "500-1999", "2000-9999", "10000+"
};

// ---------------------------------------------------------------------------
// Constructor
// ---------------------------------------------------------------------------
TradeStats::TradeStats(std::string symbol)
    : symbol_(std::move(symbol)) {
}

// ---------------------------------------------------------------------------
// Record from a TradeRecord (produced by BookBuilder)
// ---------------------------------------------------------------------------
void TradeStats::on_trade(const book::TradeRecord& trade) {
    record(trade.timestamp_ns,
           trade.match_number,
           trade.side,
           trade.shares,
           trade.price,
           trade.pre_trade_mid);
}

// ---------------------------------------------------------------------------
// Core record method
// ---------------------------------------------------------------------------
void TradeStats::record(uint64_t timestamp_ns, uint64_t match_number,
                         char side, uint32_t shares, int64_t price,
                         int64_t pre_trade_mid_x2) {
    TradeEvent ev{};
    ev.timestamp_ns      = timestamp_ns;
    ev.match_number      = match_number;
    ev.side              = side;
    ev.shares            = shares;
    ev.price             = price;
    ev.pre_trade_mid_x2  = pre_trade_mid_x2;

    // Compute price impact in basis points
    // impact_bps = (execution_price - mid) / mid * 10000
    // For buy trades: impact > 0 means executed above mid (price moved up)
    // For sell trades: impact < 0 means executed below mid
    if (pre_trade_mid_x2 > 0) {
        // mid = pre_trade_mid_x2 / 2.0 in fixed-point units
        // price is in fixed-point units
        // impact = (price - mid) / mid * 10000
        double mid_fp = static_cast<double>(pre_trade_mid_x2) / 2.0;
        double impact = (static_cast<double>(price) - mid_fp) / mid_fp * 10000.0;
        // For sell trades, flip sign so impact is always positive
        ev.impact_bps = (side == 'S') ? -impact : impact;
    } else {
        ev.impact_bps = 0.0;
    }

    ev.signed_flow = (side == 'B') ? static_cast<int64_t>(shares)
                                    : -static_cast<int64_t>(shares);

    if (side == 'B') buy_volume_  += shares;
    else             sell_volume_ += shares;

    events_.push_back(ev);
}

// ---------------------------------------------------------------------------
// Aggregate statistics
// ---------------------------------------------------------------------------
double TradeStats::order_flow_imbalance() const noexcept {
    uint64_t total = buy_volume_ + sell_volume_;
    if (total == 0) return 0.0;
    return static_cast<double>(static_cast<int64_t>(buy_volume_) -
                               static_cast<int64_t>(sell_volume_))
           / static_cast<double>(total);
}

double TradeStats::avg_trade_size() const noexcept {
    if (events_.empty()) return 0.0;
    uint64_t total = buy_volume_ + sell_volume_;
    return static_cast<double>(total) / static_cast<double>(events_.size());
}

double TradeStats::avg_impact_bps() const noexcept {
    if (events_.empty()) return 0.0;
    double sum = 0.0;
    for (const auto& e : events_) sum += std::abs(e.impact_bps);
    return sum / static_cast<double>(events_.size());
}

std::vector<std::pair<std::string, double>> TradeStats::impact_by_size_bucket() const {
    std::vector<std::pair<std::string, double>> result;

    for (int b = 0; b < N_BUCKETS; ++b) {
        uint32_t lo = BUCKET_BOUNDS[b];
        uint32_t hi = BUCKET_BOUNDS[b + 1];

        double sum  = 0.0;
        int    cnt  = 0;

        for (const auto& ev : events_) {
            if (ev.shares >= lo && ev.shares < hi) {
                sum += std::abs(ev.impact_bps);
                ++cnt;
            }
        }

        if (cnt > 0) {
            result.emplace_back(BUCKET_LABELS[b], sum / cnt);
        } else {
            result.emplace_back(BUCKET_LABELS[b], 0.0);
        }
    }

    return result;
}

// ---------------------------------------------------------------------------
// CSV output
// ---------------------------------------------------------------------------
std::string TradeStats::csv_header() {
    return "timestamp_ns,match_number,side,shares,price,pre_trade_mid_x2,"
           "impact_bps,signed_flow";
}

void TradeStats::write_csv(std::ostream& os) const {
    os << csv_header() << "\n";
    for (const auto& ev : events_) {
        os << ev.timestamp_ns     << ","
           << ev.match_number     << ","
           << ev.side             << ","
           << ev.shares           << ","
           << ev.price            << ","
           << ev.pre_trade_mid_x2 << ","
           << std::fixed << std::setprecision(4)
           << ev.impact_bps       << ","
           << ev.signed_flow      << "\n";
    }
}

void TradeStats::write_flow_csv(std::ostream& os, uint64_t bucket_seconds) const {
    if (events_.empty()) return;

    os << "bucket_ts_ns,buy_volume,sell_volume,trade_count,net_flow\n";

    using BucketMap = std::map<uint64_t, std::tuple<uint64_t, uint64_t, uint64_t>>;
    BucketMap buckets;

    for (const auto& ev : events_) {
        uint64_t bucket = ts::floor_n_seconds(ev.timestamp_ns, bucket_seconds);
        auto& [buy, sell, cnt] = buckets[bucket];
        if (ev.side == 'B') buy  += ev.shares;
        else                sell += ev.shares;
        ++cnt;
    }

    for (const auto& [bucket_ts, vals] : buckets) {
        auto [buy, sell, cnt] = vals;
        int64_t net = static_cast<int64_t>(buy) - static_cast<int64_t>(sell);
        os << bucket_ts << ","
           << buy  << ","
           << sell << ","
           << cnt  << ","
           << net  << "\n";
    }
}

} // namespace analytics
} // namespace itch
