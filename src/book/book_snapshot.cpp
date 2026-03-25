// src/book/book_snapshot.cpp
// Point-in-time book state capture implementation.

#include "book/book_snapshot.hpp"
#include "util/timestamp.hpp"
#include "itch/fields.hpp"

#include <sstream>
#include <iomanip>
#include <algorithm>
#include <climits>
#include <cstdio>

namespace itch {
namespace book {

// ---------------------------------------------------------------------------
// BookSnapshot::capture
// ---------------------------------------------------------------------------
BookSnapshot BookSnapshot::capture(const BookBuilder& book,
                                   uint64_t timestamp_ns,
                                   int depth) {
    BookSnapshot snap{};
    snap.timestamp_ns    = timestamp_ns;
    snap.symbol          = book.symbol();
    snap.stock_locate    = 0;  // Not stored in BookBuilder directly
    snap.bid_levels      = book.bids(depth);
    snap.ask_levels      = book.asks(depth);
    snap.best_bid        = book.best_bid();
    snap.best_ask        = book.best_ask();
    snap.spread          = book.spread();
    snap.mid_price_x2    = book.mid_price_x2();
    snap.spread_bps      = book.spread_bps();
    snap.bid_total_shares = book.total_bid_shares();
    snap.ask_total_shares = book.total_ask_shares();
    snap.bid_levels_count = book.bid_level_count();
    snap.ask_levels_count = book.ask_level_count();
    snap.total_orders    = book.order_count();
    return snap;
}

// ---------------------------------------------------------------------------
// BookSnapshot::summary_line
// ---------------------------------------------------------------------------
std::string BookSnapshot::summary_line() const {
    char buf[256];
    double bid_d  = (best_bid > 0)          ? price::to_double(best_bid) : 0.0;
    double ask_d  = (best_ask < INT64_MAX)   ? price::to_double(best_ask) : 0.0;
    double spd    = (spread_bps > 0)         ? spread_bps : 0.0;

    snprintf(buf, sizeof(buf),
             "[%s] %s  bid=%.4f ask=%.4f spread=%.2fbps orders=%zu",
             ts::format_seconds(timestamp_ns).c_str(),
             symbol.c_str(),
             bid_d, ask_d, spd,
             total_orders);
    return std::string(buf);
}

// ---------------------------------------------------------------------------
// BookSnapshot::format_book
// Prints a depth-of-book table like a market data terminal
// ---------------------------------------------------------------------------
std::string BookSnapshot::format_book(int display_depth) const {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(4);

    oss << "=== " << symbol << " @ " << ts::format(timestamp_ns) << " ===\n";
    oss << std::setw(12) << "QTY"
        << std::setw(4)  << " "
        << std::setw(10) << "BID"
        << " | "
        << std::setw(10) << "ASK"
        << std::setw(4)  << " "
        << std::setw(12) << "QTY"
        << "\n";
    oss << std::string(56, '-') << "\n";

    int n = std::max(static_cast<int>(bid_levels.size()),
                     static_cast<int>(ask_levels.size()));
    n = std::min(n, display_depth);

    for (int i = 0; i < n; ++i) {
        // Bid side
        if (i < static_cast<int>(bid_levels.size())) {
            oss << std::setw(12) << bid_levels[i].qty
                << std::setw(4)  << " "
                << std::setw(10) << price::to_double(bid_levels[i].price);
        } else {
            oss << std::setw(26) << " ";
        }

        oss << " | ";

        // Ask side
        if (i < static_cast<int>(ask_levels.size())) {
            oss << std::setw(10) << price::to_double(ask_levels[i].price)
                << std::setw(4)  << " "
                << std::setw(12) << ask_levels[i].qty;
        }
        oss << "\n";
    }

    if (best_bid > 0 && best_ask < INT64_MAX) {
        oss << std::string(56, '-') << "\n";
        oss << "Spread: " << std::setprecision(2) << spread_bps << " bps  ";
        oss << "Mid: " << std::setprecision(4)
            << price::to_double(mid_price_x2 / 2) << "\n";
    }

    return oss.str();
}

// ---------------------------------------------------------------------------
// CSV output
// ---------------------------------------------------------------------------
std::string BookSnapshot::csv_header() {
    return "timestamp_ns,symbol,best_bid,best_ask,spread_bps,mid_price_x2,"
           "bid_total_shares,ask_total_shares,bid_levels,ask_levels,total_orders";
}

std::string BookSnapshot::to_csv_row() const {
    char buf[512];
    snprintf(buf, sizeof(buf),
             "%llu,%s,%lld,%lld,%.4f,%lld,%llu,%llu,%zu,%zu,%zu",
             (unsigned long long)timestamp_ns,
             symbol.c_str(),
             (long long)best_bid,
             (long long)(best_ask == INT64_MAX ? -1 : best_ask),
             spread_bps,
             (long long)mid_price_x2,
             (unsigned long long)bid_total_shares,
             (unsigned long long)ask_total_shares,
             bid_levels_count,
             ask_levels_count,
             total_orders);
    return std::string(buf);
}

void BookSnapshot::print(std::ostream& os, int display_depth) const {
    os << format_book(display_depth);
}

// ---------------------------------------------------------------------------
// SnapshotSeries
// ---------------------------------------------------------------------------
const BookSnapshot* SnapshotSeries::nearest(uint64_t target_ns) const noexcept {
    if (snapshots_.empty()) return nullptr;
    if (snapshots_.size() == 1) return &snapshots_[0];

    // Binary search for lower bound
    size_t lo = 0, hi = snapshots_.size() - 1;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (snapshots_[mid].timestamp_ns < target_ns) lo = mid + 1;
        else hi = mid;
    }

    // Pick nearest between lo and lo-1
    if (lo == 0) return &snapshots_[0];
    uint64_t d1 = target_ns - snapshots_[lo-1].timestamp_ns;
    uint64_t d2 = snapshots_[lo].timestamp_ns - target_ns;
    return (d1 <= d2) ? &snapshots_[lo-1] : &snapshots_[lo];
}

const BookSnapshot* SnapshotSeries::at_or_before(uint64_t target_ns) const noexcept {
    if (snapshots_.empty()) return nullptr;
    size_t lo = 0, hi = snapshots_.size();
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (snapshots_[mid].timestamp_ns <= target_ns) lo = mid + 1;
        else hi = mid;
    }
    if (lo == 0) return nullptr;
    return &snapshots_[lo - 1];
}

void SnapshotSeries::write_csv(std::ostream& os) const {
    os << BookSnapshot::csv_header() << "\n";
    for (const auto& snap : snapshots_) {
        os << snap.to_csv_row() << "\n";
    }
}

} // namespace book
} // namespace itch
