// src/analytics/depth_tracker.cpp
// Queue depth heatmap data tracker.

#include "analytics/depth_tracker.hpp"
#include "itch/fields.hpp"
#include "util/timestamp.hpp"

#include <iomanip>
#include <sstream>
#include <cmath>

namespace itch {
namespace analytics {

DepthTracker::DepthTracker(std::string symbol, uint64_t interval_ns, int levels)
    : symbol_(std::move(symbol))
    , interval_ns_(interval_ns)
    , levels_(levels) {
}

void DepthTracker::update(uint64_t timestamp_ns, const book::BookBuilder& book) {
    if (last_snapshot_ns_ == 0 || timestamp_ns - last_snapshot_ns_ >= interval_ns_) {
        snapshot(timestamp_ns, book);
    }
}

void DepthTracker::snapshot(uint64_t timestamp_ns, const book::BookBuilder& book) {
    last_snapshot_ns_ = timestamp_ns;
    record_snapshot(timestamp_ns, book);
}

void DepthTracker::record_snapshot(uint64_t ts, const book::BookBuilder& book) {
    if (!book.has_two_sided_quote()) return;

    int64_t mid_x2 = book.mid_price_x2();
    double  mid_d  = static_cast<double>(mid_x2) / 20000.0;  // mid in dollars

    auto bid_levels = book.bids(levels_);
    auto ask_levels = book.asks(levels_);

    for (int i = 0; i < static_cast<int>(bid_levels.size()); ++i) {
        DepthRow row{};
        row.timestamp_ns    = ts;
        row.mid_price_x2    = mid_x2;
        row.level           = i + 1;
        row.side            = 'B';
        double price_d      = price::to_double(static_cast<uint32_t>(bid_levels[i].price));
        row.price_offset_bps = (price_d - mid_d) / mid_d * 10000.0;
        row.qty             = bid_levels[i].qty;
        row.order_count     = bid_levels[i].order_count;
        rows_.push_back(row);
    }

    for (int i = 0; i < static_cast<int>(ask_levels.size()); ++i) {
        DepthRow row{};
        row.timestamp_ns    = ts;
        row.mid_price_x2    = mid_x2;
        row.level           = i + 1;
        row.side            = 'S';
        double price_d      = price::to_double(static_cast<uint32_t>(ask_levels[i].price));
        row.price_offset_bps = (price_d - mid_d) / mid_d * 10000.0;
        row.qty             = ask_levels[i].qty;
        row.order_count     = ask_levels[i].order_count;
        rows_.push_back(row);
    }
}

std::string DepthTracker::csv_header() {
    return "timestamp_ns,mid_price_x2,level,side,price_offset_bps,qty,order_count";
}

void DepthTracker::write_csv(std::ostream& os) const {
    os << csv_header() << "\n";
    for (const auto& row : rows_) {
        os << row.timestamp_ns      << ","
           << row.mid_price_x2      << ","
           << row.level             << ","
           << row.side              << ","
           << std::fixed << std::setprecision(4)
           << row.price_offset_bps  << ","
           << row.qty               << ","
           << row.order_count       << "\n";
    }
}

} // namespace analytics
} // namespace itch
