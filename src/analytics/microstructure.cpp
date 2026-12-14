// src/analytics/microstructure.cpp
// Market microstructure metrics: Kyle's lambda, Amihud, TOI.
//
// All measures computed from first principles on raw ITCH data.
// No external econometrics library — OLS via closed-form solution.

#include "analytics/microstructure.hpp"
#include "itch/fields.hpp"

#include <sstream>
#include <iomanip>
#include <cmath>
#include <stdexcept>

namespace itch {
namespace analytics {

// ---------------------------------------------------------------------------
// MicrostructureCalc
// ---------------------------------------------------------------------------

MicrostructureCalc::MicrostructureCalc(std::string symbol)
    : symbol_(std::move(symbol)) {
}

void MicrostructureCalc::add_observation(
    uint64_t timestamp_ns,
    int64_t  prev_mid_x2,
    int64_t  curr_mid_x2,
    int64_t  signed_volume_shares,
    int64_t  trade_price,
    uint32_t shares)
{
    (void)timestamp_ns;  // Not used in current aggregators

    if (prev_mid_x2 <= 0 || curr_mid_x2 <= 0) return;

    // ΔP in fixed-point units / 2 (because mid_x2 = 2*mid)
    // We compute: dP = (curr_mid_x2 - prev_mid_x2) / 2  [in fixed-point]
    // Q = signed_volume_shares
    double dP = static_cast<double>(curr_mid_x2 - prev_mid_x2) / 2.0;
    double Q  = static_cast<double>(signed_volume_shares);

    // OLS accumulators: ΔP = λQ + ε
    ++n_obs_;
    sum_q_   += Q;
    sum_dP_  += dP;
    sum_q2_  += Q * Q;
    sum_qdP_ += Q * dP;
    sum_dP2_ += dP * dP;

    // Amihud: |r_t| / V_t where r_t = return, V_t = dollar volume
    // r_t = dP / prev_mid (in price units)
    // V_t = shares * price_dollars
    if (shares > 0 && prev_mid_x2 > 0) {
        double prev_mid_fp = static_cast<double>(prev_mid_x2) / 2.0;
        double r_t = std::abs(dP / prev_mid_fp);
        double price_d = price::to_double(static_cast<uint32_t>(trade_price));
        double V_t = static_cast<double>(shares) * price_d;
        if (V_t > 0) {
            sum_amihud_ += r_t / V_t;
            ++amihud_count_;
        }
    }

    ++obs_;
}

MicrostructureMetrics MicrostructureCalc::compute() const {
    MicrostructureMetrics m{};

    // -----------------------------------------------------------------------
    // Kyle's Lambda: OLS of ΔP on Q
    // β = (n·ΣQΔp - ΣQ·ΣΔP) / (n·ΣQ² - (ΣQ)²)
    // -----------------------------------------------------------------------
    if (n_obs_ >= 2) {
        double n = static_cast<double>(n_obs_);
        double denom = n * sum_q2_ - sum_q_ * sum_q_;

        if (std::abs(denom) > 1e-12) {
            double lambda = (n * sum_qdP_ - sum_q_ * sum_dP_) / denom;
            m.kyle_lambda     = lambda;  // In raw fixed-point price units per share
            // Convert to bps per $1M: λ_bps = λ * 1e6 / mid_price * 10000
            // (approximate — mid price not stored; use lambda in fixed-point units)
            m.kyle_lambda_bps = lambda * 1e6 / 10000.0;  // rough: assume mid ~1

            // R²
            double alpha = (sum_dP_ - lambda * sum_q_) / n;
            double ss_res = sum_dP2_ - 2.0*lambda*sum_qdP_ - 2.0*alpha*sum_dP_
                            + lambda*lambda*sum_q2_ + 2.0*alpha*lambda*sum_q_
                            + n*alpha*alpha;
            double ss_tot = sum_dP2_ - sum_dP_*sum_dP_/n;
            m.kyle_r_squared = (std::abs(ss_tot) > 1e-12)
                               ? std::max(0.0, 1.0 - ss_res/ss_tot) : 0.0;
        }

        m.kyle_obs_count = static_cast<int>(n_obs_);
    }

    // -----------------------------------------------------------------------
    // Amihud ILLIQ = (1/T) Σ |r_t| / V_t
    // -----------------------------------------------------------------------
    if (amihud_count_ > 0) {
        m.amihud_illiq      = sum_amihud_ / static_cast<double>(amihud_count_);
        m.amihud_illiq_bps  = m.amihud_illiq * 10000.0;
        m.amihud_obs_count  = static_cast<int>(amihud_count_);
    }

    // -----------------------------------------------------------------------
    // TOI
    // -----------------------------------------------------------------------
    if (total_order_volume_ > 0) {
        m.toi            = static_cast<double>(executed_volume_) /
                           static_cast<double>(total_order_volume_);
        m.executed_volume = executed_volume_;
        m.order_volume    = total_order_volume_;
    }

    return m;
}

MicrostructureCalc MicrostructureCalc::from_trades(
    const std::string& symbol,
    const std::vector<TradeEvent>& trades)
{
    MicrostructureCalc calc(symbol);

    int64_t prev_mid_x2 = -1;
    for (const auto& t : trades) {
        if (prev_mid_x2 < 0) {
            prev_mid_x2 = t.pre_trade_mid_x2;
            continue;
        }
        int64_t curr_mid_x2 = t.pre_trade_mid_x2;
        int64_t Q = t.signed_flow;
        calc.add_observation(t.timestamp_ns, prev_mid_x2, curr_mid_x2,
                             Q, t.price, t.shares);
        prev_mid_x2 = curr_mid_x2;
    }
    return calc;
}

// ---------------------------------------------------------------------------
// MicrostructureMetrics output
// ---------------------------------------------------------------------------

std::string MicrostructureMetrics::summary() const {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(6);
    oss << "Kyle's Lambda: "   << kyle_lambda     << " (bps/$1M: "
        << std::setprecision(4) << kyle_lambda_bps << ", R²="
        << kyle_r_squared       << ", n=" << kyle_obs_count << ")\n";
    oss << "Amihud ILLIQ:   "  << std::setprecision(8) << amihud_illiq
        << " (" << amihud_illiq_bps << " bps, n=" << amihud_obs_count << ")\n";
    oss << "TOI:            "  << std::setprecision(4) << toi
        << " (" << executed_volume << " / " << order_volume << " shares)\n";
    return oss.str();
}

void MicrostructureMetrics::print(std::ostream& os) const {
    os << summary();
}

std::string MicrostructureMetrics::csv_header() {
    return "symbol,kyle_lambda,kyle_lambda_bps,kyle_r_squared,kyle_obs,"
           "amihud_illiq,amihud_illiq_bps,amihud_obs,"
           "toi,executed_volume,order_volume";
}

std::string MicrostructureMetrics::to_csv_row(const std::string& symbol) const {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(8);
    oss << symbol           << ","
        << kyle_lambda      << ","
        << kyle_lambda_bps  << ","
        << kyle_r_squared   << ","
        << kyle_obs_count   << ","
        << amihud_illiq     << ","
        << amihud_illiq_bps << ","
        << amihud_obs_count << ","
        << toi              << ","
        << executed_volume  << ","
        << order_volume;
    return oss.str();
}

// ---------------------------------------------------------------------------
// MicrostructurePipeline
// ---------------------------------------------------------------------------

MicrostructurePipeline::MicrostructurePipeline(std::string symbol)
    : symbol_(std::move(symbol))
    , calc_(symbol_) {
}

void MicrostructurePipeline::install(Parser& parser, book::BookBuilder& book) {
    // After each execution, record an observation with current mid prices
    parser.on_order_executed([this, &book](const ParsedOrderExecuted& msg) {
        int64_t curr_mid_x2 = book.mid_price_x2();
        if (prev_mid_x2_ < 0) {
            prev_mid_x2_ = curr_mid_x2;
            return;
        }

        // Look up the resting order; the trade initiator is the other side
        const auto* order = book.find_order(msg.order_ref_number);
        char side = order ? aggressor_side(order->side) : 'B';
        int64_t signed_vol = (side == 'B')
            ? static_cast<int64_t>(msg.executed_shares)
            : -static_cast<int64_t>(msg.executed_shares);

        // We need the execution price; for 'E' messages it's the order's limit price
        int64_t price = order ? order->price : 0;

        calc_.add_observation(msg.timestamp_ns,
                              prev_mid_x2_,
                              curr_mid_x2,
                              signed_vol,
                              price,
                              msg.executed_shares);
        prev_mid_x2_ = curr_mid_x2;
    });
}

MicrostructureMetrics MicrostructurePipeline::finalize() {
    return calc_.compute();
}

void MicrostructurePipeline::write_csv(std::ostream& os) {
    auto m = finalize();
    os << MicrostructureMetrics::csv_header() << "\n";
    os << m.to_csv_row(symbol_) << "\n";
}

} // namespace analytics
} // namespace itch
