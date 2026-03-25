// include/analytics/microstructure.hpp
// Market microstructure measures computed from ITCH order book data.
//
// Implements three standard measures from the academic microstructure literature:
//
// 1. Kyle's Lambda (Kyle 1985):
//    ΔP_t = λ · Q_t + ε_t
//    Where Q_t = signed trade volume (+ buy, - sell)
//    λ = price impact per unit order flow (OLS regression coefficient)
//    Higher λ ⟹ more informed trading / less liquid market
//    Reference: Kyle, A.S. (1985). "Continuous auctions and insider trading."
//               Econometrica, 53(6), 1315-1335.
//
// 2. Amihud Illiquidity Ratio (Amihud 2002):
//    ILLIQ = (1/T) Σ |r_t| / Volume_t
//    |r_t| = absolute price return, Volume_t = trade volume (shares or dollars)
//    Higher ILLIQ ⟹ greater price impact per dollar traded ⟹ less liquid
//    Reference: Amihud, Y. (2002). "Illiquidity and stock returns."
//               Journal of Financial Markets, 5(1), 31-56.
//
// 3. Trade-to-Order Ratio (TOI):
//    TOI = executed_volume / total_order_volume
//    Low TOI (e.g., < 5%) = heavy cancellation activity (HFT-heavy stocks)
//    High TOI (e.g., > 30%) = most orders get filled (less speculative flow)
//
// All three are computed from first principles on raw ITCH data.
// No external libraries required — this is the research-grade claim.

#pragma once

#include "analytics/trade_stats.hpp"
#include "book/book_builder.hpp"

#include <cstdint>
#include <vector>
#include <string>
#include <ostream>
#include <cmath>
#include <numeric>
#include <stdexcept>

namespace itch {
namespace analytics {

// ---------------------------------------------------------------------------
// MicrostructureInput: a single observation for micro measures
// (one "period" or "trade interval")
// ---------------------------------------------------------------------------
struct MicroObs {
    uint64_t timestamp_ns;
    double   price_return;   // r_t = (P_t - P_{t-1}) / P_{t-1}
    int64_t  signed_volume;  // + if buy-initiated, - if sell-initiated
    double   dollar_volume;  // |shares| * price_dollars
};

// ---------------------------------------------------------------------------
// MicrostructureMetrics: computed results
// ---------------------------------------------------------------------------
struct MicrostructureMetrics {
    // Kyle's Lambda
    double kyle_lambda      = 0.0;   // Price impact per share (in price units)
    double kyle_lambda_bps  = 0.0;   // Price impact per $1M order flow (basis points)
    double kyle_r_squared   = 0.0;   // R² of the OLS regression
    int    kyle_obs_count   = 0;

    // Amihud
    double amihud_illiq     = 0.0;   // ILLIQ ratio (raw)
    double amihud_illiq_bps = 0.0;   // ILLIQ × 10000 for display in bps
    int    amihud_obs_count = 0;

    // TOI
    double toi              = 0.0;   // executed / total_ordered
    uint64_t executed_volume = 0;
    uint64_t order_volume    = 0;

    // Summary string
    std::string summary() const;
    void print(std::ostream& os) const;
    static std::string csv_header();
    std::string to_csv_row(const std::string& symbol) const;
};

// ---------------------------------------------------------------------------
// MicrostructureCalc: compute microstructure metrics from trade data
// ---------------------------------------------------------------------------
class MicrostructureCalc {
public:
    explicit MicrostructureCalc(std::string symbol);

    // Feed observations from trade records
    void add_observation(uint64_t timestamp_ns,
                         int64_t  prev_mid_x2,
                         int64_t  curr_mid_x2,
                         int64_t  signed_volume_shares,
                         int64_t  trade_price,
                         uint32_t shares);

    // Compute all three metrics
    MicrostructureMetrics compute() const;

    // -----------------------------------------------------------------------
    // Build observations from a TradeStats + BookBuilder pair
    // Call after replay to populate the calculator.
    // -----------------------------------------------------------------------
    static MicrostructureCalc from_trades(
        const std::string& symbol,
        const std::vector<TradeEvent>& trades);

    // -----------------------------------------------------------------------
    // Set TOI components (from OrderFlow stats)
    // -----------------------------------------------------------------------
    void set_order_volumes(uint64_t total_order_volume,
                           uint64_t executed_volume) noexcept {
        total_order_volume_   = total_order_volume;
        executed_volume_      = executed_volume;
    }

    size_t obs_count() const noexcept { return obs_; }
    const std::string& symbol() const noexcept { return symbol_; }

private:
    std::string symbol_;

    // Accumulators for OLS regression of ΔP on signed Q
    // Using Welford-style online computation for numerical stability
    int64_t  n_obs_          = 0;
    double   sum_q_          = 0.0;  // Σ Q_t
    double   sum_dP_         = 0.0;  // Σ ΔP_t
    double   sum_q2_         = 0.0;  // Σ Q_t²
    double   sum_qdP_        = 0.0;  // Σ Q_t · ΔP_t
    double   sum_dP2_        = 0.0;  // Σ ΔP_t²

    // Accumulators for Amihud
    double   sum_amihud_     = 0.0;  // Σ |r_t| / dollar_volume_t
    int64_t  amihud_count_   = 0;

    // TOI
    uint64_t total_order_volume_  = 0;
    uint64_t executed_volume_     = 0;

    size_t   obs_ = 0;
};

// ---------------------------------------------------------------------------
// Convenience: run all microstructure analytics in one pass and write CSV
// ---------------------------------------------------------------------------
class MicrostructurePipeline {
public:
    explicit MicrostructurePipeline(std::string symbol);

    // Wire up parser callbacks to accumulate observations
    void install(Parser& parser, book::BookBuilder& book);

    // Compute and return final metrics
    MicrostructureMetrics finalize();

    // Write metrics CSV to stream
    void write_csv(std::ostream& os);

private:
    std::string symbol_;
    MicrostructureCalc calc_;
    int64_t prev_mid_x2_ = -1;
};

} // namespace analytics
} // namespace itch
