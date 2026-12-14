// include/itch/fields.hpp
// ITCH 5.0 message type constants and field enumerations.
// Reference: NASDAQ TotalView-ITCH 5.0 Specification, Section 4 (Message Formats)
// https://www.nasdaqtrader.com/content/technicalsupport/specifications/dataproducts/NQTVITCHspecification.pdf

#pragma once

#include <cstdint>
#include <string_view>

namespace itch {

// ---------------------------------------------------------------------------
// Message type codes — Section 4.1 of the ITCH 5.0 spec.
// Each code is a single ASCII character identifying the message type.
// ---------------------------------------------------------------------------
namespace msg_type {

    // System / administrative
    inline constexpr char SystemEvent            = 'S';  // Sec 4.1  — Market open/close/halt indicators
    inline constexpr char StockDirectory         = 'R';  // Sec 4.2  — Symbol metadata (name, lot size, etc.)
    inline constexpr char StockTradingAction     = 'H';  // Sec 4.3  — Trading halts and resumes
    inline constexpr char RegSHORestriction      = 'Y';  // Sec 4.4  — Reg SHO short-sale circuit breaker

    // Market participant position
    inline constexpr char MarketParticipantPos   = 'L';  // Sec 4.5  — Market participant data

    // MWCB (Market-Wide Circuit Breaker)
    inline constexpr char MWCBDeclineLevel       = 'V';  // Sec 4.6  — MWCB breach levels
    inline constexpr char MWCBStatus             = 'W';  // Sec 4.6  — MWCB status

    // IPO
    inline constexpr char IPOQuotingPeriodUpdate = 'K';  // Sec 4.7  — IPO quoting period

    // LULD (Limit Up-Limit Down)
    inline constexpr char LULDAuctionCollar      = 'J';  // Sec 4.8  — LULD auction collar

    // Operational halt
    inline constexpr char OperationalHalt        = 'h';  // Sec 4.9  — Operational trading halt

    // Order book events — these are the core of LOB reconstruction
    inline constexpr char AddOrder               = 'A';  // Sec 4.10 — New resting order (no MPID)
    inline constexpr char AddOrderMPID           = 'F';  // Sec 4.11 — New resting order with market participant ID
    inline constexpr char OrderExecuted          = 'E';  // Sec 4.12 — Partial or full execution at limit price
    inline constexpr char OrderExecutedWithPrice = 'C';  // Sec 4.13 — Execution at a price different from limit
    inline constexpr char OrderCancel            = 'X';  // Sec 4.14 — Partial cancel (quantity reduction)
    inline constexpr char OrderDelete            = 'D';  // Sec 4.15 — Full cancel (order removed entirely)
    inline constexpr char OrderReplace           = 'U';  // Sec 4.16 — Cancel + re-add at new price/qty

    // Trade messages (non-order-book)
    inline constexpr char Trade                  = 'P';  // Sec 4.17 — Non-displayable trade (odd lot, etc.)
    inline constexpr char CrossTrade             = 'Q';  // Sec 4.18 — Opening/closing/intraday cross
    inline constexpr char BrokenTrade            = 'B';  // Sec 4.19 — Trade bust/cancellation

    // Net Order Imbalance Indicator
    inline constexpr char NOII                   = 'I';  // Sec 4.20 — Pre-open and closing imbalance

    // Retail Price Improvement
    inline constexpr char RPII                   = 'N';  // Sec 4.21 — Retail Price Improvement Indicator

    // Direct Listing
    inline constexpr char DirectListingWithCapitalRaise = 'O';  // Sec 4.22

} // namespace msg_type

// ---------------------------------------------------------------------------
// Side indicator — used in Add Order and trade messages
// ---------------------------------------------------------------------------
enum class Side : char {
    Buy  = 'B',
    Sell = 'S'
};

inline constexpr bool is_buy(char c)  noexcept { return c == 'B'; }
inline constexpr bool is_sell(char c) noexcept { return c == 'S'; }

// Order Executed / Executed-with-Price messages report fills of a *resting*
// order. The side that initiated the trade is the opposite one: hitting a
// resting bid is a sell, lifting a resting offer is a buy.
inline constexpr char aggressor_side(char resting_side) noexcept {
    return resting_side == 'B' ? 'S' : 'B';
}

// ---------------------------------------------------------------------------
// System event codes — Section 4.1
// ---------------------------------------------------------------------------
namespace system_event {
    inline constexpr char StartMessages     = 'O';  // Start of Messages
    inline constexpr char StartSystemHours  = 'S';  // Start of System Hours
    inline constexpr char StartMarketHours  = 'Q';  // Start of Market Hours
    inline constexpr char EndMarketHours    = 'M';  // End of Market Hours
    inline constexpr char EndSystemHours    = 'E';  // End of System Hours
    inline constexpr char EndMessages       = 'C';  // End of Messages
}

// ---------------------------------------------------------------------------
// Market category codes — Section 4.2
// ---------------------------------------------------------------------------
namespace market_category {
    inline constexpr char NasdaqGlobalSelectMarket = 'Q';
    inline constexpr char NasdaqGlobalMarket       = 'G';
    inline constexpr char NasdaqCapitalMarket      = 'S';
    inline constexpr char NYSE                     = 'N';
    inline constexpr char NYSEMkt                  = 'A';
    inline constexpr char NYSEArca                 = 'P';
    inline constexpr char BATS_Z                   = 'Z';
    inline constexpr char InvestorsExchange        = 'V';
    inline constexpr char NotAvailable             = ' ';
}

// ---------------------------------------------------------------------------
// Financial status codes — Section 4.2
// ---------------------------------------------------------------------------
namespace financial_status {
    inline constexpr char Normal                   = 'N';
    inline constexpr char Deficient               = 'D';
    inline constexpr char Delinquent              = 'E';
    inline constexpr char Bankrupt               = 'Q';
    inline constexpr char Suspended              = 'S';
    inline constexpr char DeficientAndBankrupt   = 'G';
    inline constexpr char DeficientAndDelinquent = 'H';
    inline constexpr char DelinquentAndBankrupt  = 'J';
    inline constexpr char AllThree              = 'K';
    inline constexpr char CreationsAndRedemptionsSuspended = 'C';
    inline constexpr char NotApplicable          = ' ';
}

// ---------------------------------------------------------------------------
// Trading state codes — Section 4.3
// ---------------------------------------------------------------------------
namespace trading_state {
    inline constexpr char Halted            = 'H';
    inline constexpr char Paused            = 'P';
    inline constexpr char QuotationOnly     = 'Q';
    inline constexpr char Trading           = 'T';
}

// ---------------------------------------------------------------------------
// Cross type codes — Section 4.18
// ---------------------------------------------------------------------------
namespace cross_type {
    inline constexpr char Opening          = 'O';
    inline constexpr char Closing          = 'C';
    inline constexpr char IPOOrHaltResume  = 'H';
    inline constexpr char Intraday        = 'I';
}

// ---------------------------------------------------------------------------
// NOII imbalance direction codes — Section 4.20
// ---------------------------------------------------------------------------
namespace imbalance_direction {
    inline constexpr char Buy              = 'B';
    inline constexpr char Sell             = 'S';
    inline constexpr char NoImbalance     = 'N';
    inline constexpr char InsufficientOrders = 'O';
}

// ---------------------------------------------------------------------------
// Price utility: ITCH prices are 4-implied-decimal fixed-point integers.
// NEVER convert to float internally; only convert at display/output time.
// Raw value 1500000 = $150.0000
// ---------------------------------------------------------------------------
namespace price {
    inline constexpr uint32_t SCALE = 10000;  // 4 decimal places

    // Display conversion: use ONLY for output, never for internal comparisons
    inline constexpr double to_double(uint32_t raw) noexcept {
        return static_cast<double>(raw) / static_cast<double>(SCALE);
    }
    // Overload for int64_t book prices (stored as cast-from-uint32 ITCH values).
    // Avoids uint32_t truncation for callers holding int64_t level prices.
    inline constexpr double to_double(int64_t raw) noexcept {
        return static_cast<double>(raw) / static_cast<double>(SCALE);
    }

    // Integer cents (2 decimal places)
    inline constexpr uint32_t to_cents(uint32_t raw) noexcept {
        return raw / 100;
    }

    // Basis-point spread: (ask - bid) * 10000 / mid
    // All arguments in raw fixed-point units. Result in basis points * 10000 (integer).
    inline constexpr int64_t spread_bps_x10000(int64_t bid, int64_t ask) noexcept {
        if (bid <= 0 || ask <= 0) return -1;
        int64_t mid = (bid + ask);  // 2 * mid in raw units
        return (ask - bid) * 2LL * 10000LL * 10000LL / mid;
    }

    // Human-readable spread in basis points (floating-point, for output only)
    inline double spread_bps(int64_t bid, int64_t ask) noexcept {
        if (bid <= 0 || ask <= 0) return -1.0;
        double mid = static_cast<double>(bid + ask) / 2.0;
        double spd = static_cast<double>(ask - bid);
        return (spd / mid) * 10000.0;
    }
}

// ---------------------------------------------------------------------------
// Printable message type name (for decode/debug output)
// ---------------------------------------------------------------------------
inline constexpr std::string_view msg_type_name(char t) noexcept {
    switch (t) {
        case msg_type::SystemEvent:            return "SystemEvent";
        case msg_type::StockDirectory:         return "StockDirectory";
        case msg_type::StockTradingAction:     return "StockTradingAction";
        case msg_type::RegSHORestriction:      return "RegSHORestriction";
        case msg_type::MarketParticipantPos:   return "MarketParticipantPosition";
        case msg_type::MWCBDeclineLevel:       return "MWCBDeclineLevel";
        case msg_type::MWCBStatus:             return "MWCBStatus";
        case msg_type::IPOQuotingPeriodUpdate: return "IPOQuotingPeriodUpdate";
        case msg_type::LULDAuctionCollar:      return "LULDAuctionCollar";
        case msg_type::OperationalHalt:        return "OperationalHalt";
        case msg_type::AddOrder:               return "AddOrder";
        case msg_type::AddOrderMPID:           return "AddOrderMPID";
        case msg_type::OrderExecuted:          return "OrderExecuted";
        case msg_type::OrderExecutedWithPrice: return "OrderExecutedWithPrice";
        case msg_type::OrderCancel:            return "OrderCancel";
        case msg_type::OrderDelete:            return "OrderDelete";
        case msg_type::OrderReplace:           return "OrderReplace";
        case msg_type::Trade:                  return "Trade";
        case msg_type::CrossTrade:             return "CrossTrade";
        case msg_type::BrokenTrade:            return "BrokenTrade";
        case msg_type::NOII:                   return "NOII";
        case msg_type::RPII:                   return "RPII";
        default:                               return "Unknown";
    }
}

} // namespace itch
