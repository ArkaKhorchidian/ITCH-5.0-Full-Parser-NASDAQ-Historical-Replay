// include/analytics/order_flow.hpp
// Order arrival rate, cancellation rate, and TOI (Trade-to-Order ratio).
//
// Tracks:
//   - Order arrival rate: new orders per second
//   - Cancel rate: cancellations per second (cancel + delete + replace)
//   - Trade rate: executions per second
//   - TOI (Trade-to-Order Imbalance): executed_volume / total_order_volume
//     Low TOI is typical in HFT-heavy stocks (many cancellations)
//
// CSV output per time bucket:
//   timestamp_ns,bucket_seconds,add_count,cancel_count,execute_count,
//   replace_count,add_volume,cancel_volume,execute_volume,toi

#pragma once

#include "itch/parser.hpp"

#include <cstdint>
#include <vector>
#include <string>
#include <ostream>
#include <unordered_map>

namespace itch {
namespace analytics {

// ---------------------------------------------------------------------------
// FlowBucket: aggregated order flow statistics for one time interval
// ---------------------------------------------------------------------------
struct FlowBucket {
    uint64_t timestamp_ns;      // Bucket start time
    uint64_t bucket_duration_ns;

    // Event counts
    uint64_t add_count      = 0;
    uint64_t cancel_count   = 0;
    uint64_t delete_count   = 0;
    uint64_t replace_count  = 0;
    uint64_t execute_count  = 0;

    // Volume (shares)
    uint64_t add_volume     = 0;
    uint64_t cancel_volume  = 0;
    uint64_t execute_volume = 0;

    // Rates per second (computed from counts / duration)
    double add_rate()     const noexcept;
    double cancel_rate()  const noexcept;
    double execute_rate() const noexcept;

    // TOI = executed_volume / (add_volume + cancel_volume + execute_volume)
    double toi() const noexcept;

    // Total cancel events (cancel + delete + replace)
    uint64_t total_cancel_events() const noexcept {
        return cancel_count + delete_count + replace_count;
    }
};

// ---------------------------------------------------------------------------
// OrderFlow: accumulates per-bucket order flow statistics
// ---------------------------------------------------------------------------
class OrderFlow {
public:
    // bucket_ns: time bucket size (default 60 seconds)
    explicit OrderFlow(std::string symbol,
                       uint64_t bucket_ns = 60'000'000'000ULL);

    // Call from parser callbacks
    void on_add_order(const ParsedAddOrder& msg);
    void on_add_order_mpid(const ParsedAddOrderMPID& msg);
    void on_order_cancel(const ParsedOrderCancel& msg);
    void on_order_delete(const ParsedOrderDelete& msg);
    void on_order_replace(const ParsedOrderReplace& msg);
    void on_order_executed(const ParsedOrderExecuted& msg);
    void on_order_executed_with_price(const ParsedOrderExecutedWithPrice& msg);

    // Finalize: flush the current bucket
    void finalize();

    // -----------------------------------------------------------------------
    // Access
    // -----------------------------------------------------------------------
    const std::vector<FlowBucket>& buckets() const noexcept { return buckets_; }
    size_t bucket_count() const noexcept { return buckets_.size(); }

    // Overall TOI for the session
    double session_toi() const noexcept;

    // Peak order arrival rate (orders/second)
    double peak_add_rate() const noexcept;

    // -----------------------------------------------------------------------
    // CSV output
    // -----------------------------------------------------------------------
    static std::string csv_header();
    void write_csv(std::ostream& os) const;

    const std::string& symbol() const noexcept { return symbol_; }

private:
    std::string symbol_;
    uint64_t    bucket_ns_;

    std::vector<FlowBucket> buckets_;
    FlowBucket current_;

    uint64_t total_add_volume_     = 0;
    uint64_t total_execute_volume_ = 0;

    void maybe_advance(uint64_t timestamp_ns);
    FlowBucket& get_or_create_bucket(uint64_t timestamp_ns);
};

// ---------------------------------------------------------------------------
// Inline implementations
// ---------------------------------------------------------------------------

inline double FlowBucket::add_rate() const noexcept {
    if (bucket_duration_ns == 0) return 0.0;
    return static_cast<double>(add_count) /
           (static_cast<double>(bucket_duration_ns) / 1e9);
}

inline double FlowBucket::cancel_rate() const noexcept {
    if (bucket_duration_ns == 0) return 0.0;
    return static_cast<double>(total_cancel_events()) /
           (static_cast<double>(bucket_duration_ns) / 1e9);
}

inline double FlowBucket::execute_rate() const noexcept {
    if (bucket_duration_ns == 0) return 0.0;
    return static_cast<double>(execute_count) /
           (static_cast<double>(bucket_duration_ns) / 1e9);
}

inline double FlowBucket::toi() const noexcept {
    if (add_volume == 0) return 0.0;
    return static_cast<double>(execute_volume) /
           static_cast<double>(add_volume);
}

} // namespace analytics
} // namespace itch
