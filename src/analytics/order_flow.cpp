// src/analytics/order_flow.cpp
// Order arrival rate, cancellation rate, and TOI (Trade-to-Order ratio).

#include "analytics/order_flow.hpp"
#include "util/timestamp.hpp"

#include <iomanip>
#include <sstream>
#include <algorithm>
#include <cmath>

namespace itch {
namespace analytics {

OrderFlow::OrderFlow(std::string symbol, uint64_t bucket_ns)
    : symbol_(std::move(symbol))
    , bucket_ns_(bucket_ns) {
    current_.bucket_duration_ns = bucket_ns;
    current_.timestamp_ns       = 0;
}

FlowBucket& OrderFlow::get_or_create_bucket(uint64_t timestamp_ns) {
    uint64_t bucket_start = (timestamp_ns / bucket_ns_) * bucket_ns_;

    if (current_.timestamp_ns == 0) {
        current_.timestamp_ns = bucket_start;
        return current_;
    }

    if (bucket_start == current_.timestamp_ns) {
        return current_;
    }

    // New bucket: flush current and start fresh
    buckets_.push_back(current_);
    current_ = FlowBucket{};
    current_.timestamp_ns       = bucket_start;
    current_.bucket_duration_ns = bucket_ns_;
    return current_;
}

void OrderFlow::on_add_order(const ParsedAddOrder& msg) {
    auto& b = get_or_create_bucket(msg.timestamp_ns);
    ++b.add_count;
    b.add_volume += msg.shares;
    total_add_volume_ += msg.shares;
}

void OrderFlow::on_add_order_mpid(const ParsedAddOrderMPID& msg) {
    auto& b = get_or_create_bucket(msg.timestamp_ns);
    ++b.add_count;
    b.add_volume += msg.shares;
    total_add_volume_ += msg.shares;
}

void OrderFlow::on_order_cancel(const ParsedOrderCancel& msg) {
    auto& b = get_or_create_bucket(msg.timestamp_ns);
    ++b.cancel_count;
    b.cancel_volume += msg.cancelled_shares;
}

void OrderFlow::on_order_delete(const ParsedOrderDelete& msg) {
    auto& b = get_or_create_bucket(msg.timestamp_ns);
    ++b.delete_count;
    // We don't track deleted shares here (no qty in delete message)
}

void OrderFlow::on_order_replace(const ParsedOrderReplace& msg) {
    auto& b = get_or_create_bucket(msg.timestamp_ns);
    ++b.replace_count;
    ++b.add_count;  // Replace creates a new order
    b.add_volume += msg.shares;
    total_add_volume_ += msg.shares;
}

void OrderFlow::on_order_executed(const ParsedOrderExecuted& msg) {
    auto& b = get_or_create_bucket(msg.timestamp_ns);
    ++b.execute_count;
    b.execute_volume += msg.executed_shares;
    total_execute_volume_ += msg.executed_shares;
}

void OrderFlow::on_order_executed_with_price(const ParsedOrderExecutedWithPrice& msg) {
    auto& b = get_or_create_bucket(msg.timestamp_ns);
    ++b.execute_count;
    b.execute_volume += msg.executed_shares;
    total_execute_volume_ += msg.executed_shares;
}

void OrderFlow::finalize() {
    if (current_.timestamp_ns > 0) {
        buckets_.push_back(current_);
        current_ = FlowBucket{};
    }
}

double OrderFlow::session_toi() const noexcept {
    if (total_add_volume_ == 0) return 0.0;
    return static_cast<double>(total_execute_volume_) /
           static_cast<double>(total_add_volume_);
}

double OrderFlow::peak_add_rate() const noexcept {
    double peak = 0.0;
    for (const auto& b : buckets_) {
        peak = std::max(peak, b.add_rate());
    }
    if (current_.timestamp_ns > 0) {
        peak = std::max(peak, current_.add_rate());
    }
    return peak;
}

std::string OrderFlow::csv_header() {
    return "timestamp_ns,bucket_duration_ns,add_count,cancel_count,delete_count,"
           "replace_count,execute_count,add_volume,cancel_volume,execute_volume,"
           "add_rate,cancel_rate,execute_rate,toi";
}

void OrderFlow::write_csv(std::ostream& os) const {
    os << csv_header() << "\n";

    auto write_bucket = [&](const FlowBucket& b) {
        os << b.timestamp_ns        << ","
           << b.bucket_duration_ns  << ","
           << b.add_count           << ","
           << b.cancel_count        << ","
           << b.delete_count        << ","
           << b.replace_count       << ","
           << b.execute_count       << ","
           << b.add_volume          << ","
           << b.cancel_volume       << ","
           << b.execute_volume      << ","
           << std::fixed << std::setprecision(2)
           << b.add_rate()          << ","
           << b.cancel_rate()       << ","
           << b.execute_rate()      << ","
           << std::setprecision(6)
           << b.toi()               << "\n";
    };

    for (const auto& b : buckets_) write_bucket(b);
    // Include current (unflushed) bucket if populated
    if (current_.timestamp_ns > 0) write_bucket(current_);
}

} // namespace analytics
} // namespace itch
