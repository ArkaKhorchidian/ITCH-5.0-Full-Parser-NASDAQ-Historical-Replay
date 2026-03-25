// src/analytics/spread_tracker.cpp
// Bid-ask spread distribution and intraday spread curve tracker.

#include "analytics/spread_tracker.hpp"
#include "itch/fields.hpp"
#include "util/timestamp.hpp"

#include <sstream>
#include <iomanip>
#include <cmath>
#include <map>
#include <algorithm>

namespace itch {
namespace analytics {

SpreadTracker::SpreadTracker(std::string symbol, uint64_t interval_ns)
    : symbol_(std::move(symbol))
    , interval_ns_(interval_ns) {
}

void SpreadTracker::record(uint64_t ts, int64_t bid, int64_t ask) {
    if (bid <= 0 || ask <= 0 || ask <= bid) return;

    SpreadObservation obs{};
    obs.timestamp_ns  = ts;
    obs.bid           = bid;
    obs.ask           = ask;
    obs.spread_bps    = price::spread_bps(bid, ask);
    obs.mid_price_x2  = bid + ask;

    if (obs.spread_bps > 0) {
        min_spread_bps_ = std::min(min_spread_bps_, obs.spread_bps);
        max_spread_bps_ = std::max(max_spread_bps_, obs.spread_bps);
    }

    observations_.push_back(obs);
}

void SpreadTracker::on_trade(uint64_t ts, int64_t bid, int64_t ask) {
    record(ts, bid, ask);
}

void SpreadTracker::on_tick(uint64_t ts, int64_t bid, int64_t ask) {
    record(ts, bid, ask);
    last_tick_ns_ = ts;
}

void SpreadTracker::update(uint64_t ts, int64_t bid, int64_t ask, bool is_trade) {
    if (is_trade) {
        on_trade(ts, bid, ask);
    } else if (interval_ns_ > 0 && ts - last_tick_ns_ >= interval_ns_) {
        on_tick(ts, bid, ask);
    }
}

double SpreadTracker::time_weighted_avg_spread_bps() const noexcept {
    if (observations_.size() < 2) return avg_spread_bps();

    double weighted_sum = 0.0;
    double total_time   = 0.0;

    for (size_t i = 0; i + 1 < observations_.size(); ++i) {
        uint64_t duration = observations_[i+1].timestamp_ns - observations_[i].timestamp_ns;
        double dt = static_cast<double>(duration);
        weighted_sum += observations_[i].spread_bps * dt;
        total_time   += dt;
    }

    if (total_time <= 0.0) return avg_spread_bps();
    return weighted_sum / total_time;
}

double SpreadTracker::avg_spread_bps() const noexcept {
    if (observations_.empty()) return 0.0;
    double sum = 0.0;
    for (const auto& obs : observations_) sum += obs.spread_bps;
    return sum / static_cast<double>(observations_.size());
}

std::string SpreadTracker::csv_header() {
    return "timestamp_ns,bid,ask,spread_bps,mid_price_x2";
}

void SpreadTracker::write_csv(std::ostream& os) const {
    os << csv_header() << "\n";
    for (const auto& obs : observations_) {
        os << obs.timestamp_ns << ","
           << obs.bid          << ","
           << obs.ask          << ","
           << std::fixed << std::setprecision(4) << obs.spread_bps << ","
           << obs.mid_price_x2 << "\n";
    }
}

void SpreadTracker::write_intraday_csv(std::ostream& os, uint64_t bucket_seconds) const {
    if (observations_.empty()) return;

    (void)(bucket_seconds * 1'000'000'000ULL);  // bucket_ns used implicitly via floor_n_seconds
    os << "bucket_ts_ns,avg_spread_bps,min_spread_bps,max_spread_bps,observation_count\n";

    // Bucket observations
    std::map<uint64_t, std::vector<double>> buckets;
    for (const auto& obs : observations_) {
        uint64_t bucket = ts::floor_n_seconds(obs.timestamp_ns, bucket_seconds);
        buckets[bucket].push_back(obs.spread_bps);
    }

    for (const auto& [bucket_ts, spreads] : buckets) {
        double sum = 0.0;
        double mn  = spreads[0], mx = spreads[0];
        for (double s : spreads) {
            sum += s;
            mn = std::min(mn, s);
            mx = std::max(mx, s);
        }
        double avg = sum / static_cast<double>(spreads.size());

        os << bucket_ts << ","
           << std::fixed << std::setprecision(4)
           << avg << "," << mn << "," << mx << ","
           << spreads.size() << "\n";
    }
}

} // namespace analytics
} // namespace itch
