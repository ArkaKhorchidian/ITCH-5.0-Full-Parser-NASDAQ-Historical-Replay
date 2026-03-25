// include/itch/protocol.hpp
// NASDAQ TotalView-ITCH 5.0 message structs — all packed, all big-endian.
//
// CRITICAL BYTE-ORDER NOTE: Every multi-byte integer field in ITCH is
// transmitted in big-endian (network) byte order. On little-endian hosts
// (x86/arm64), you MUST call ntohs() on uint16_t fields and ntohl() on
// uint32_t fields before using them. uint64_t fields require manual byte-swap
// (see parse_uint64_be in timestamp.hpp). The 6-byte timestamp field is
// handled by parse_timestamp() — DO NOT cast it directly to uint64_t.
//
// Reference: NASDAQ TotalView-ITCH 5.0 Specification
// https://www.nasdaqtrader.com/content/technicalsupport/specifications/dataproducts/NQTVITCHspecification.pdf

#pragma once

#include <cstdint>
#include <arpa/inet.h>  // ntohs, ntohl

namespace itch {

// ---------------------------------------------------------------------------
// Helper: parse a big-endian uint64_t from a pointer (8 bytes).
// Required because ntohl operates on 32-bit values; for 64-bit we use
// __builtin_bswap64 which compiles to a single BSWAP instruction on x86.
// ---------------------------------------------------------------------------
inline uint64_t parse_uint64_be(const void* p) noexcept {
    uint64_t v;
    __builtin_memcpy(&v, p, sizeof(v));
    return __builtin_bswap64(v);
}

// ---------------------------------------------------------------------------
// Helper: parse a big-endian uint32_t from a pointer (4 bytes).
// ---------------------------------------------------------------------------
inline uint32_t parse_uint32_be(const void* p) noexcept {
    uint32_t v;
    __builtin_memcpy(&v, p, sizeof(v));
    return __builtin_bswap32(v);
}

// ---------------------------------------------------------------------------
// Helper: parse a big-endian uint16_t from a pointer (2 bytes).
// ---------------------------------------------------------------------------
inline uint16_t parse_uint16_be(const void* p) noexcept {
    uint16_t v;
    __builtin_memcpy(&v, p, sizeof(v));
    return __builtin_bswap16(v);
}

// ---------------------------------------------------------------------------
// Timestamp: 6-byte big-endian nanoseconds since midnight.
// Spec section 3.1. This is NOT a standard integer size — it must be parsed
// byte-by-byte. Commonly misimplemented as a 64-bit read (reads 2 extra bytes).
// ---------------------------------------------------------------------------
inline uint64_t parse_timestamp(const uint8_t ts[6]) noexcept {
    return (uint64_t)ts[0] << 40 | (uint64_t)ts[1] << 32 |
           (uint64_t)ts[2] << 24 | (uint64_t)ts[3] << 16 |
           (uint64_t)ts[4] <<  8 | (uint64_t)ts[5];
}

// ---------------------------------------------------------------------------
// Section 4.1 — System Event Message
// Indicates system-level events (start/end of trading day, etc.)
// Length: 12 bytes
// ---------------------------------------------------------------------------
struct SystemEventMessage {
    char     msg_type;          // Always 'S'
    uint16_t stock_locate;      // Always 0 for system events (big-endian)
    uint16_t tracking_number;   // NASDAQ internal tracking (big-endian)
    uint8_t  timestamp[6];      // Nanoseconds since midnight — use parse_timestamp()
    char     event_code;        // See system_event namespace in fields.hpp
} __attribute__((packed));

static_assert(sizeof(SystemEventMessage) == 12, "SystemEventMessage must be 12 bytes");

// ---------------------------------------------------------------------------
// Section 4.2 — Stock Directory Message
// Contains symbol metadata including market category, lot size, and price tiers.
// Length: 39 bytes
// ---------------------------------------------------------------------------
struct StockDirectoryMessage {
    char     msg_type;              // Always 'R'
    uint16_t stock_locate;          // Stock locate code (index into symbol table) (big-endian)
    uint16_t tracking_number;       // NASDAQ internal tracking (big-endian)
    uint8_t  timestamp[6];          // Nanoseconds since midnight
    char     stock[8];              // Symbol, space-padded right (e.g. "AAPL    ")
    char     market_category;       // See market_category namespace
    char     financial_status;      // See financial_status namespace
    uint32_t round_lot_size;        // Standard round lot size (big-endian)
    char     round_lots_only;       // 'Y' or 'N'
    char     issue_classification;  // NASDAQ issue classification
    char     issue_sub_type[2];     // NASDAQ issue sub-type
    char     authenticity;          // 'P' = production, 'T' = test
    char     short_sale_threshold;  // 'Y', 'N', or ' '
    char     ipo_flag;              // 'Y', 'N', or ' '
    char     luld_reference_price_tier;  // '1', '2', or ' '
    char     etp_flag;              // 'Y', 'N', or ' '
    uint32_t etp_leverage_factor;   // ETP leverage factor (big-endian)
    char     inverse_indicator;     // 'Y' or 'N'
} __attribute__((packed));

static_assert(sizeof(StockDirectoryMessage) == 39, "StockDirectoryMessage must be 39 bytes");

// ---------------------------------------------------------------------------
// Section 4.3 — Stock Trading Action Message
// Signals trading halts, pauses, and resumes.
// Length: 25 bytes
// ---------------------------------------------------------------------------
struct StockTradingActionMessage {
    char     msg_type;          // Always 'H'
    uint16_t stock_locate;      // (big-endian)
    uint16_t tracking_number;   // (big-endian)
    uint8_t  timestamp[6];
    char     stock[8];          // Space-padded symbol
    char     trading_state;     // 'H'=halted, 'P'=paused, 'Q'=quotation only, 'T'=trading
    char     reserved;          // Reserved field
    char     reason[4];         // Trading action reason code
} __attribute__((packed));

static_assert(sizeof(StockTradingActionMessage) == 25, "StockTradingActionMessage must be 25 bytes");

// ---------------------------------------------------------------------------
// Section 4.4 — Reg SHO Short Sale Price Test Restricted Indicator
// Indicates when a stock is subject to Reg SHO restrictions.
// Length: 20 bytes
// ---------------------------------------------------------------------------
struct RegSHORestrictionMessage {
    char     msg_type;          // Always 'Y'
    uint16_t stock_locate;      // (big-endian)
    uint16_t tracking_number;   // (big-endian)
    uint8_t  timestamp[6];
    char     stock[8];          // Space-padded symbol
    char     reg_sho_action;    // '0'=no restriction, '1'=activated, '2'=continued
} __attribute__((packed));

static_assert(sizeof(RegSHORestrictionMessage) == 20, "RegSHORestrictionMessage must be 20 bytes");

// ---------------------------------------------------------------------------
// Section 4.5 — Market Participant Position Message
// Describes the position of a market participant (MPID) for a stock.
// Length: 26 bytes
// ---------------------------------------------------------------------------
struct MarketParticipantPositionMessage {
    char     msg_type;          // Always 'L'
    uint16_t stock_locate;      // (big-endian)
    uint16_t tracking_number;   // (big-endian)
    uint8_t  timestamp[6];
    char     mpid[4];           // Market participant identifier (ASCII)
    char     stock[8];          // Space-padded symbol
    char     primary_market_maker;  // 'Y' or 'N'
    char     market_maker_mode;     // 'N','P','S','R','L'
    char     market_participant_state;  // 'A','E','W','S','D'
} __attribute__((packed));

static_assert(sizeof(MarketParticipantPositionMessage) == 26, "MarketParticipantPositionMessage must be 26 bytes");

// ---------------------------------------------------------------------------
// Section 4.6 — MWCB Decline Level Message ('V')
// Sets the three Market-Wide Circuit Breaker decline level prices.
// Length: 35 bytes
// ---------------------------------------------------------------------------
struct MWCBDeclineLevelMessage {
    char     msg_type;          // Always 'V'
    uint16_t stock_locate;      // Always 0 (big-endian)
    uint16_t tracking_number;   // (big-endian)
    uint8_t  timestamp[6];
    uint64_t level1;            // Level 1 price (8-byte fixed-point, big-endian)
    uint64_t level2;            // Level 2 price
    uint64_t level3;            // Level 3 price
} __attribute__((packed));

static_assert(sizeof(MWCBDeclineLevelMessage) == 35, "MWCBDeclineLevelMessage must be 35 bytes");

// ---------------------------------------------------------------------------
// Section 4.6 — MWCB Status Message ('W')
// Indicates a MWCB breach or resumption.
// Length: 12 bytes
// ---------------------------------------------------------------------------
struct MWCBStatusMessage {
    char     msg_type;          // Always 'W'
    uint16_t stock_locate;      // Always 0 (big-endian)
    uint16_t tracking_number;   // (big-endian)
    uint8_t  timestamp[6];
    char     breached_level;    // '1', '2', or '3'
} __attribute__((packed));

static_assert(sizeof(MWCBStatusMessage) == 12, "MWCBStatusMessage must be 12 bytes");

// ---------------------------------------------------------------------------
// Section 4.7 — IPO Quoting Period Update ('K')
// Length: 28 bytes
// ---------------------------------------------------------------------------
struct IPOQuotingPeriodUpdateMessage {
    char     msg_type;              // Always 'K'
    uint16_t stock_locate;          // (big-endian)
    uint16_t tracking_number;       // (big-endian)
    uint8_t  timestamp[6];
    char     stock[8];              // Space-padded symbol
    uint32_t ipo_quotation_release_time;  // Seconds since midnight (big-endian)
    char     ipo_quotation_release_qualifier;  // 'A' or 'C'
    uint32_t ipo_price;             // Fixed-point, 4 decimal places (big-endian)
} __attribute__((packed));

static_assert(sizeof(IPOQuotingPeriodUpdateMessage) == 28, "IPOQuotingPeriodUpdateMessage must be 28 bytes");

// ---------------------------------------------------------------------------
// Section 4.8 — LULD Auction Collar Message ('J')
// Limit Up-Limit Down auction collar for a stock.
// Length: 35 bytes
// ---------------------------------------------------------------------------
struct LULDAuctionCollarMessage {
    char     msg_type;                  // Always 'J'
    uint16_t stock_locate;              // (big-endian)
    uint16_t tracking_number;           // (big-endian)
    uint8_t  timestamp[6];
    char     stock[8];                  // Space-padded symbol
    uint32_t auction_collar_reference_price;  // Fixed-point (big-endian)
    uint32_t upper_auction_collar_price;      // Fixed-point (big-endian)
    uint32_t lower_auction_collar_price;      // Fixed-point (big-endian)
    uint32_t auction_collar_extension;        // (big-endian)
} __attribute__((packed));

static_assert(sizeof(LULDAuctionCollarMessage) == 35, "LULDAuctionCollarMessage must be 35 bytes");

// ---------------------------------------------------------------------------
// Section 4.9 — Operational Halt Message ('h')
// Length: 21 bytes
// ---------------------------------------------------------------------------
struct OperationalHaltMessage {
    char     msg_type;          // Always 'h'
    uint16_t stock_locate;      // (big-endian)
    uint16_t tracking_number;   // (big-endian)
    uint8_t  timestamp[6];
    char     stock[8];          // Space-padded symbol
    char     market_code;       // 'Q' = NASDAQ, 'B' = BX, 'X' = PSX
    char     operational_halt_action;  // 'H' = halted, 'T' = trading
} __attribute__((packed));

static_assert(sizeof(OperationalHaltMessage) == 21, "OperationalHaltMessage must be 21 bytes");

// ---------------------------------------------------------------------------
// Section 4.10 — Add Order Message (no MPID) — 'A'
// The fundamental book-building message: a new resting limit order.
// Length: 36 bytes
//
// PRICE: uint32 with 4 implied decimal places. Raw 1500000 = $150.0000.
//        Use ntohl() to convert from network byte order.
//        NEVER convert to float for internal comparisons.
// ---------------------------------------------------------------------------
struct AddOrderMessage {
    char     msg_type;          // Always 'A'
    uint16_t stock_locate;      // Stock locate code (maps to symbol) — ntohs() required
    uint16_t tracking_number;   // NASDAQ internal tracking — ntohs() required
    uint8_t  timestamp[6];      // 6-byte nanoseconds since midnight — use parse_timestamp()
    uint64_t order_ref_number;  // Unique order reference — parse_uint64_be() required
    char     buy_sell;          // 'B' = buy, 'S' = sell
    uint32_t shares;            // Order quantity — ntohl() required
    char     stock[8];          // Symbol, space-padded right
    uint32_t price;             // Fixed-point price (4 decimal places) — ntohl() required
} __attribute__((packed));

static_assert(sizeof(AddOrderMessage) == 36, "AddOrderMessage must be 36 bytes");

// ---------------------------------------------------------------------------
// Section 4.11 — Add Order with MPID Attribution — 'F'
// Same as AddOrder but includes a 4-char market participant identifier.
// Length: 40 bytes
// ---------------------------------------------------------------------------
struct AddOrderMPIDMessage {
    char     msg_type;          // Always 'F'
    uint16_t stock_locate;      // (big-endian)
    uint16_t tracking_number;   // (big-endian)
    uint8_t  timestamp[6];
    uint64_t order_ref_number;  // (big-endian) — parse_uint64_be()
    char     buy_sell;          // 'B' or 'S'
    uint32_t shares;            // (big-endian)
    char     stock[8];          // Space-padded symbol
    uint32_t price;             // Fixed-point (big-endian)
    char     attribution[4];    // Market participant identifier (MPID)
} __attribute__((packed));

static_assert(sizeof(AddOrderMPIDMessage) == 40, "AddOrderMPIDMessage must be 40 bytes");

// ---------------------------------------------------------------------------
// Section 4.12 — Order Executed Message — 'E'
// Signals that an existing order (identified by order_ref_number) was
// partially or fully executed at its limit price.
// Length: 31 bytes
// ---------------------------------------------------------------------------
struct OrderExecutedMessage {
    char     msg_type;          // Always 'E'
    uint16_t stock_locate;      // (big-endian)
    uint16_t tracking_number;   // (big-endian)
    uint8_t  timestamp[6];
    uint64_t order_ref_number;  // Order being executed — parse_uint64_be()
    uint32_t executed_shares;   // Number of shares executed — ntohl()
    uint64_t match_number;      // Unique match identifier — parse_uint64_be()
} __attribute__((packed));

static_assert(sizeof(OrderExecutedMessage) == 31, "OrderExecutedMessage must be 31 bytes");

// ---------------------------------------------------------------------------
// Section 4.13 — Order Executed with Price Message — 'C'
// Execution at a price different from the order's limit price.
// This occurs in cross events and other special scenarios.
// Length: 36 bytes
// ---------------------------------------------------------------------------
struct OrderExecutedWithPriceMessage {
    char     msg_type;          // Always 'C'
    uint16_t stock_locate;      // (big-endian)
    uint16_t tracking_number;   // (big-endian)
    uint8_t  timestamp[6];
    uint64_t order_ref_number;  // Order being executed — parse_uint64_be()
    uint32_t executed_shares;   // Shares executed — ntohl()
    uint64_t match_number;      // Unique match identifier — parse_uint64_be()
    char     printable;         // 'Y' = trade prints on tape, 'N' = non-printable
    uint32_t execution_price;   // Actual execution price (fixed-point) — ntohl()
} __attribute__((packed));

static_assert(sizeof(OrderExecutedWithPriceMessage) == 36, "OrderExecutedWithPriceMessage must be 36 bytes");

// ---------------------------------------------------------------------------
// Section 4.14 — Order Cancel Message — 'X'
// Partial cancellation: reduces the visible quantity of an order.
// The order remains in the book with (original_qty - cancelled_shares).
// Length: 23 bytes
// ---------------------------------------------------------------------------
struct OrderCancelMessage {
    char     msg_type;          // Always 'X'
    uint16_t stock_locate;      // (big-endian)
    uint16_t tracking_number;   // (big-endian)
    uint8_t  timestamp[6];
    uint64_t order_ref_number;  // Order being reduced — parse_uint64_be()
    uint32_t cancelled_shares;  // Quantity to remove — ntohl()
} __attribute__((packed));

static_assert(sizeof(OrderCancelMessage) == 23, "OrderCancelMessage must be 23 bytes");

// ---------------------------------------------------------------------------
// Section 4.15 — Order Delete Message — 'D'
// Full cancellation: the order is completely removed from the book.
// Length: 19 bytes
// ---------------------------------------------------------------------------
struct OrderDeleteMessage {
    char     msg_type;          // Always 'D'
    uint16_t stock_locate;      // (big-endian)
    uint16_t tracking_number;   // (big-endian)
    uint8_t  timestamp[6];
    uint64_t order_ref_number;  // Order to remove — parse_uint64_be()
} __attribute__((packed));

static_assert(sizeof(OrderDeleteMessage) == 19, "OrderDeleteMessage must be 19 bytes");

// ---------------------------------------------------------------------------
// Section 4.16 — Order Replace Message — 'U'
// Atomically cancels one order and replaces it with a new one at a
// (possibly) different price and quantity. The new order gets a new
// order_ref_number; the old one must be purged from the book.
// Length: 35 bytes
// ---------------------------------------------------------------------------
struct OrderReplaceMessage {
    char     msg_type;                  // Always 'U'
    uint16_t stock_locate;              // (big-endian)
    uint16_t tracking_number;           // (big-endian)
    uint8_t  timestamp[6];
    uint64_t original_order_ref_number; // Old order to remove — parse_uint64_be()
    uint64_t new_order_ref_number;      // New order reference — parse_uint64_be()
    uint32_t shares;                    // New quantity — ntohl()
    uint32_t price;                     // New price (fixed-point) — ntohl()
} __attribute__((packed));

static_assert(sizeof(OrderReplaceMessage) == 35, "OrderReplaceMessage must be 35 bytes");

// ---------------------------------------------------------------------------
// Section 4.17 — Trade Message (non-cross) — 'P'
// Records a non-displayable trade (e.g., odd-lot or internalized).
// Does NOT correspond to a visible order book order.
// Length: 44 bytes
// ---------------------------------------------------------------------------
struct TradeMessage {
    char     msg_type;          // Always 'P'
    uint16_t stock_locate;      // (big-endian)
    uint16_t tracking_number;   // (big-endian)
    uint8_t  timestamp[6];
    uint64_t order_ref_number;  // Reference to the buy order (non-book) — parse_uint64_be()
    char     buy_sell;          // 'B' or 'S' — aggressor side
    uint32_t shares;            // Trade size — ntohl()
    char     stock[8];          // Space-padded symbol
    uint32_t price;             // Trade price (fixed-point) — ntohl()
    uint64_t match_number;      // Unique match identifier — parse_uint64_be()
} __attribute__((packed));

static_assert(sizeof(TradeMessage) == 44, "TradeMessage must be 44 bytes");

// ---------------------------------------------------------------------------
// Section 4.18 — Cross Trade Message — 'Q'
// Records the execution price and volume of an opening, closing, or
// intraday cross. These set the official opening/closing prices.
// Length: 40 bytes
// ---------------------------------------------------------------------------
struct CrossTradeMessage {
    char     msg_type;          // Always 'Q'
    uint16_t stock_locate;      // (big-endian)
    uint16_t tracking_number;   // (big-endian)
    uint8_t  timestamp[6];
    uint64_t shares;            // Matched quantity in cross — parse_uint64_be()
    char     stock[8];          // Space-padded symbol
    uint32_t cross_price;       // Cross price (fixed-point) — ntohl()
    uint64_t match_number;      // Unique match identifier — parse_uint64_be()
    char     cross_type;        // See cross_type namespace in fields.hpp
} __attribute__((packed));

static_assert(sizeof(CrossTradeMessage) == 40, "CrossTradeMessage must be 40 bytes");

// ---------------------------------------------------------------------------
// Section 4.19 — Broken Trade / Order Execution Message — 'B'
// Cancels a previously reported trade. Match number identifies which trade.
// Length: 19 bytes
// ---------------------------------------------------------------------------
struct BrokenTradeMessage {
    char     msg_type;          // Always 'B'
    uint16_t stock_locate;      // (big-endian)
    uint16_t tracking_number;   // (big-endian)
    uint8_t  timestamp[6];
    uint64_t match_number;      // Trade to bust — parse_uint64_be()
} __attribute__((packed));

static_assert(sizeof(BrokenTradeMessage) == 19, "BrokenTradeMessage must be 19 bytes");

// ---------------------------------------------------------------------------
// Section 4.20 — Net Order Imbalance Indicator (NOII) — 'I'
// Published before the open and close to indicate order imbalances.
// Length: 50 bytes
// ---------------------------------------------------------------------------
struct NOIIMessage {
    char     msg_type;              // Always 'I'
    uint16_t stock_locate;          // (big-endian)
    uint16_t tracking_number;       // (big-endian)
    uint8_t  timestamp[6];
    uint64_t paired_shares;         // Shares matched at reference price — parse_uint64_be()
    uint64_t imbalance_shares;      // Unmatched shares — parse_uint64_be()
    char     imbalance_direction;   // 'B','S','N','O' — see imbalance_direction namespace
    char     stock[8];              // Space-padded symbol
    uint32_t far_price;             // Far clearing price (fixed-point) — ntohl()
    uint32_t near_price;            // Near clearing price (fixed-point) — ntohl()
    uint32_t current_reference_price;  // Current reference price (fixed-point) — ntohl()
    char     cross_type;            // 'O'=open, 'C'=close, 'H'=halt/IPO, 'I'=intraday
    char     price_variation_indicator;  // Price variation category
} __attribute__((packed));

static_assert(sizeof(NOIIMessage) == 50, "NOIIMessage must be 50 bytes");

// ---------------------------------------------------------------------------
// Section 4.21 — Retail Price Improvement Indicator (RPII) — 'N'
// Indicates retail interest for a stock.
// Length: 20 bytes
// ---------------------------------------------------------------------------
struct RPIIMessage {
    char     msg_type;          // Always 'N'
    uint16_t stock_locate;      // (big-endian)
    uint16_t tracking_number;   // (big-endian)
    uint8_t  timestamp[6];
    char     stock[8];          // Space-padded symbol
    char     interest_flag;     // 'B'=buy, 'S'=sell, 'A'=both, 'N'=none
} __attribute__((packed));

static_assert(sizeof(RPIIMessage) == 20, "RPIIMessage must be 20 bytes");

// ---------------------------------------------------------------------------
// Section 4.22 — Direct Listing with Capital Raise — 'O'
// Length: 48 bytes
// ---------------------------------------------------------------------------
struct DirectListingWithCapitalRaiseMessage {
    char     msg_type;                      // Always 'O'
    uint16_t stock_locate;                  // (big-endian)
    uint16_t tracking_number;               // (big-endian)
    uint8_t  timestamp[6];
    char     stock[8];                      // Space-padded symbol
    char     open_eligibility_status;       // Eligibility indicator
    uint32_t minimum_allowed_price;         // Fixed-point (big-endian)
    uint32_t maximum_allowed_price;         // Fixed-point (big-endian)
    uint32_t near_execution_price;          // Fixed-point (big-endian)
    uint64_t near_execution_time;           // Nanoseconds — parse_uint64_be()
    uint32_t lower_price_range_collar;      // Fixed-point (big-endian)
    uint32_t upper_price_range_collar;      // Fixed-point (big-endian)
} __attribute__((packed));

static_assert(sizeof(DirectListingWithCapitalRaiseMessage) == 48,
              "DirectListingWithCapitalRaiseMessage must be 48 bytes");

} // namespace itch
