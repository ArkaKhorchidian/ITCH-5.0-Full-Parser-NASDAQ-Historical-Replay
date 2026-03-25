// include/util/timestamp.hpp
// ITCH 5.0 nanosecond timestamp utilities.
//
// ITCH timestamps are 6-byte big-endian integers representing nanoseconds
// since midnight of the trading day. This is a non-standard integer width
// and must be parsed byte-by-byte — do NOT simply cast to uint64_t, which
// would read 2 extra bytes of adjacent fields.
//
// Reference: NASDAQ TotalView-ITCH 5.0 Specification, Section 3.1

#pragma once

#include <cstdint>
#include <string>
#include <chrono>

namespace itch {
namespace ts {

// ---------------------------------------------------------------------------
// Parse a 6-byte big-endian ITCH timestamp into a uint64_t (host order).
// This is the canonical implementation — replicated in protocol.hpp but
// exposed here for use by other modules.
//
// Byte layout (big-endian): ts[0] is most significant byte.
// Maximum value: 2^48 - 1 ≈ 281 trillion ns ≈ 78 hours — far more than a
// trading day (≈57600 ns from midnight to 4pm = 57,600,000,000,000 ns).
// ---------------------------------------------------------------------------
inline uint64_t parse(const uint8_t ts[6]) noexcept {
    return (uint64_t)ts[0] << 40 | (uint64_t)ts[1] << 32 |
           (uint64_t)ts[2] << 24 | (uint64_t)ts[3] << 16 |
           (uint64_t)ts[4] <<  8 | (uint64_t)ts[5];
}

// ---------------------------------------------------------------------------
// Decompose nanoseconds-since-midnight into hours, minutes, seconds, ns.
// ---------------------------------------------------------------------------
struct TimeComponents {
    uint32_t hours;
    uint32_t minutes;
    uint32_t seconds;
    uint32_t nanoseconds;
};

inline TimeComponents decompose(uint64_t ns_since_midnight) noexcept {
    TimeComponents c{};
    c.nanoseconds = static_cast<uint32_t>(ns_since_midnight % 1'000'000'000ULL);
    uint64_t total_seconds = ns_since_midnight / 1'000'000'000ULL;
    c.seconds = static_cast<uint32_t>(total_seconds % 60);
    uint64_t total_minutes = total_seconds / 60;
    c.minutes = static_cast<uint32_t>(total_minutes % 60);
    c.hours   = static_cast<uint32_t>(total_minutes / 60);
    return c;
}

// ---------------------------------------------------------------------------
// Format a nanosecond timestamp as "HH:MM:SS.nnnnnnnnn"
// ---------------------------------------------------------------------------
inline std::string format(uint64_t ns_since_midnight) {
    auto c = decompose(ns_since_midnight);
    char buf[32];
    snprintf(buf, sizeof(buf), "%02u:%02u:%02u.%09u",
             c.hours, c.minutes, c.seconds, c.nanoseconds);
    return std::string(buf);
}

// ---------------------------------------------------------------------------
// Format a nanosecond timestamp as "HH:MM:SS" (seconds precision)
// ---------------------------------------------------------------------------
inline std::string format_seconds(uint64_t ns_since_midnight) {
    auto c = decompose(ns_since_midnight);
    char buf[16];
    snprintf(buf, sizeof(buf), "%02u:%02u:%02u",
             c.hours, c.minutes, c.seconds);
    return std::string(buf);
}

// ---------------------------------------------------------------------------
// Well-known NASDAQ trading session timestamps (nanoseconds since midnight)
// These are approximate; exact times vary by day/year.
// ---------------------------------------------------------------------------
namespace session {
    inline constexpr uint64_t PRE_MARKET_OPEN    =  4ULL * 3600 * 1'000'000'000;  //  4:00 AM
    inline constexpr uint64_t MARKET_OPEN        =  9ULL * 3600 * 1'000'000'000
                                                  + 30ULL * 60 * 1'000'000'000;   //  9:30 AM
    inline constexpr uint64_t MARKET_CLOSE       = 16ULL * 3600 * 1'000'000'000;  //  4:00 PM
    inline constexpr uint64_t POST_MARKET_CLOSE  = 20ULL * 3600 * 1'000'000'000;  //  8:00 PM

    inline bool is_core_session(uint64_t ns) noexcept {
        return ns >= MARKET_OPEN && ns < MARKET_CLOSE;
    }
    inline bool is_pre_market(uint64_t ns) noexcept {
        return ns >= PRE_MARKET_OPEN && ns < MARKET_OPEN;
    }
    inline bool is_post_market(uint64_t ns) noexcept {
        return ns >= MARKET_CLOSE && ns < POST_MARKET_CLOSE;
    }
}

// ---------------------------------------------------------------------------
// Convert nanoseconds to seconds (for time-bucketing analytics)
// ---------------------------------------------------------------------------
inline uint64_t to_seconds(uint64_t ns) noexcept {
    return ns / 1'000'000'000ULL;
}

// ---------------------------------------------------------------------------
// Convert nanoseconds to milliseconds
// ---------------------------------------------------------------------------
inline uint64_t to_millis(uint64_t ns) noexcept {
    return ns / 1'000'000ULL;
}

// ---------------------------------------------------------------------------
// Return the nearest whole second boundary (floor)
// ---------------------------------------------------------------------------
inline uint64_t floor_second(uint64_t ns) noexcept {
    return (ns / 1'000'000'000ULL) * 1'000'000'000ULL;
}

// ---------------------------------------------------------------------------
// Return the nearest N-second boundary (floor)
// ---------------------------------------------------------------------------
inline uint64_t floor_n_seconds(uint64_t ns, uint64_t n) noexcept {
    uint64_t bucket_ns = n * 1'000'000'000ULL;
    return (ns / bucket_ns) * bucket_ns;
}

} // namespace ts
} // namespace itch
