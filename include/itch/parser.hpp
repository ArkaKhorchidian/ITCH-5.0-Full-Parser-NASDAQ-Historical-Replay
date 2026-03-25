// include/itch/parser.hpp
// ITCH 5.0 binary stream parser with callback-based message dispatch.
//
// The Parser reads raw ITCH message bytes (after MoldUDP64 framing has been
// stripped) and dispatches to registered handler functions for each message
// type. Handlers are std::function callbacks — register only what you need.
//
// All byte-order conversion happens inside the parser before dispatching.
// Callbacks receive structs with host-byte-order fields (not raw big-endian).
//
// Reference: NASDAQ TotalView-ITCH 5.0 Specification, Section 4

#pragma once

#include "protocol.hpp"
#include "fields.hpp"

#include <functional>
#include <cstdint>
#include <cstring>

namespace itch {

// ---------------------------------------------------------------------------
// Parsed (host-byte-order) message variants.
// These are the structs delivered to handler callbacks — all multi-byte
// integer fields are already in host byte order after parsing.
// ---------------------------------------------------------------------------

struct ParsedSystemEvent {
    uint64_t timestamp_ns;  // Nanoseconds since midnight
    uint16_t stock_locate;
    char     event_code;
};

struct ParsedStockDirectory {
    uint64_t timestamp_ns;
    uint16_t stock_locate;
    char     stock[9];      // Null-terminated, trimmed
    char     market_category;
    char     financial_status;
    uint32_t round_lot_size;
    char     round_lots_only;
    char     issue_classification;
    char     issue_sub_type[3];
    char     authenticity;
    char     short_sale_threshold;
    char     ipo_flag;
    char     luld_reference_price_tier;
    char     etp_flag;
    uint32_t etp_leverage_factor;
    char     inverse_indicator;
};

struct ParsedStockTradingAction {
    uint64_t timestamp_ns;
    uint16_t stock_locate;
    char     stock[9];
    char     trading_state;
    char     reason[5];  // Null-terminated
};

struct ParsedRegSHORestriction {
    uint64_t timestamp_ns;
    uint16_t stock_locate;
    char     stock[9];
    char     reg_sho_action;
};

struct ParsedAddOrder {
    uint64_t timestamp_ns;
    uint16_t stock_locate;
    uint64_t order_ref_number;
    char     buy_sell;      // 'B' or 'S'
    uint32_t shares;
    char     stock[9];      // Null-terminated, trimmed
    uint32_t price;         // Fixed-point, 4 decimal places — keep as integer
};

struct ParsedAddOrderMPID {
    uint64_t timestamp_ns;
    uint16_t stock_locate;
    uint64_t order_ref_number;
    char     buy_sell;
    uint32_t shares;
    char     stock[9];
    uint32_t price;
    char     attribution[5];  // Null-terminated
};

struct ParsedOrderExecuted {
    uint64_t timestamp_ns;
    uint16_t stock_locate;
    uint64_t order_ref_number;
    uint32_t executed_shares;
    uint64_t match_number;
};

struct ParsedOrderExecutedWithPrice {
    uint64_t timestamp_ns;
    uint16_t stock_locate;
    uint64_t order_ref_number;
    uint32_t executed_shares;
    uint64_t match_number;
    char     printable;
    uint32_t execution_price;
};

struct ParsedOrderCancel {
    uint64_t timestamp_ns;
    uint16_t stock_locate;
    uint64_t order_ref_number;
    uint32_t cancelled_shares;
};

struct ParsedOrderDelete {
    uint64_t timestamp_ns;
    uint16_t stock_locate;
    uint64_t order_ref_number;
};

struct ParsedOrderReplace {
    uint64_t timestamp_ns;
    uint16_t stock_locate;
    uint64_t original_order_ref_number;
    uint64_t new_order_ref_number;
    uint32_t shares;
    uint32_t price;
};

struct ParsedTrade {
    uint64_t timestamp_ns;
    uint16_t stock_locate;
    uint64_t order_ref_number;
    char     buy_sell;
    uint32_t shares;
    char     stock[9];
    uint32_t price;
    uint64_t match_number;
};

struct ParsedCrossTrade {
    uint64_t timestamp_ns;
    uint16_t stock_locate;
    uint64_t shares;
    char     stock[9];
    uint32_t cross_price;
    uint64_t match_number;
    char     cross_type;
};

struct ParsedBrokenTrade {
    uint64_t timestamp_ns;
    uint16_t stock_locate;
    uint64_t match_number;
};

struct ParsedNOII {
    uint64_t timestamp_ns;
    uint16_t stock_locate;
    uint64_t paired_shares;
    uint64_t imbalance_shares;
    char     imbalance_direction;
    char     stock[9];
    uint32_t far_price;
    uint32_t near_price;
    uint32_t current_reference_price;
    char     cross_type;
    char     price_variation_indicator;
};

// Section 4.21 — Retail Price Improvement Indicator
struct ParsedRPII {
    uint64_t timestamp_ns;
    uint16_t stock_locate;
    char     stock[9];
    char     interest_flag;  // 'B'=buy, 'S'=sell, 'A'=both, 'N'=none
};

// Section 4.22 — Direct Listing with Capital Raise
struct ParsedDirectListing {
    uint64_t timestamp_ns;
    uint16_t stock_locate;
    char     stock[9];
    char     open_eligibility_status;
    uint32_t minimum_allowed_price;
    uint32_t maximum_allowed_price;
    uint32_t near_execution_price;
    uint64_t near_execution_time;
    uint32_t lower_price_range_collar;
    uint32_t upper_price_range_collar;
};

// ---------------------------------------------------------------------------
// Parser statistics
// ---------------------------------------------------------------------------
struct ParseStats {
    uint64_t total_messages       = 0;
    uint64_t unknown_messages     = 0;
    uint64_t truncated_messages   = 0;
    // Per-type counts
    uint64_t system_events        = 0;
    uint64_t stock_directory      = 0;
    uint64_t trading_actions      = 0;
    uint64_t add_orders           = 0;
    uint64_t add_orders_mpid      = 0;
    uint64_t order_executed       = 0;
    uint64_t order_executed_price = 0;
    uint64_t order_cancel         = 0;
    uint64_t order_delete         = 0;
    uint64_t order_replace        = 0;
    uint64_t trades               = 0;
    uint64_t cross_trades         = 0;
    uint64_t broken_trades        = 0;
    uint64_t noii                 = 0;
    uint64_t rpii                 = 0;
    uint64_t direct_listing       = 0;
    uint64_t other                = 0;
};

// ---------------------------------------------------------------------------
// Parser: dispatches raw ITCH message bytes to registered handlers.
//
// Call parse_message() for each individual ITCH message (after stripping
// the MoldUDP64 2-byte length prefix). The msg_type byte determines dispatch.
//
// All handlers are optional. Unregistered types are counted as 'other'.
// ---------------------------------------------------------------------------
class Parser {
public:
    // Handler typedefs
    using SystemEventHandler            = std::function<void(const ParsedSystemEvent&)>;
    using StockDirectoryHandler         = std::function<void(const ParsedStockDirectory&)>;
    using StockTradingActionHandler     = std::function<void(const ParsedStockTradingAction&)>;
    using RegSHORestrictionHandler      = std::function<void(const ParsedRegSHORestriction&)>;
    using AddOrderHandler               = std::function<void(const ParsedAddOrder&)>;
    using AddOrderMPIDHandler           = std::function<void(const ParsedAddOrderMPID&)>;
    using OrderExecutedHandler          = std::function<void(const ParsedOrderExecuted&)>;
    using OrderExecutedWithPriceHandler = std::function<void(const ParsedOrderExecutedWithPrice&)>;
    using OrderCancelHandler            = std::function<void(const ParsedOrderCancel&)>;
    using OrderDeleteHandler            = std::function<void(const ParsedOrderDelete&)>;
    using OrderReplaceHandler           = std::function<void(const ParsedOrderReplace&)>;
    using TradeHandler                  = std::function<void(const ParsedTrade&)>;
    using CrossTradeHandler             = std::function<void(const ParsedCrossTrade&)>;
    using BrokenTradeHandler            = std::function<void(const ParsedBrokenTrade&)>;
    using NOIIHandler                   = std::function<void(const ParsedNOII&)>;
    using RPIIHandler                   = std::function<void(const ParsedRPII&)>;
    using DirectListingHandler          = std::function<void(const ParsedDirectListing&)>;

    // Handler registration
    void on_system_event(SystemEventHandler h)                       { h_system_event_  = std::move(h); }
    void on_stock_directory(StockDirectoryHandler h)                 { h_stock_dir_     = std::move(h); }
    void on_stock_trading_action(StockTradingActionHandler h)        { h_trading_action_= std::move(h); }
    void on_reg_sho_restriction(RegSHORestrictionHandler h)          { h_reg_sho_       = std::move(h); }
    void on_add_order(AddOrderHandler h)                             { h_add_order_     = std::move(h); }
    void on_add_order_mpid(AddOrderMPIDHandler h)                    { h_add_order_mpid_= std::move(h); }
    void on_order_executed(OrderExecutedHandler h)                   { h_executed_      = std::move(h); }
    void on_order_executed_with_price(OrderExecutedWithPriceHandler h){ h_exec_price_   = std::move(h); }
    void on_order_cancel(OrderCancelHandler h)                       { h_cancel_        = std::move(h); }
    void on_order_delete(OrderDeleteHandler h)                       { h_delete_        = std::move(h); }
    void on_order_replace(OrderReplaceHandler h)                     { h_replace_       = std::move(h); }
    void on_trade(TradeHandler h)                                    { h_trade_         = std::move(h); }
    void on_cross_trade(CrossTradeHandler h)                         { h_cross_trade_   = std::move(h); }
    void on_broken_trade(BrokenTradeHandler h)                       { h_broken_trade_  = std::move(h); }
    void on_noii(NOIIHandler h)                                      { h_noii_          = std::move(h); }
    void on_rpii(RPIIHandler h)                                      { h_rpii_          = std::move(h); }
    void on_direct_listing(DirectListingHandler h)                   { h_direct_listing_= std::move(h); }

    // Parse a single raw ITCH message and dispatch to the appropriate handler.
    // msg_data: pointer to the first byte (the message type byte)
    // msg_len:  total byte length of the message
    // Returns false if msg_len is too small for the given message type.
    bool parse_message(const uint8_t* msg_data, uint16_t msg_len);

    const ParseStats& stats() const noexcept { return stats_; }
    void reset_stats() noexcept { stats_ = ParseStats{}; }

private:
    // Helpers to copy and null-terminate space-padded stock symbol fields
    static void copy_stock(char* dst, const char* src, size_t n) noexcept {
        // Copy up to n chars, then trim trailing spaces, then null-terminate
        size_t i = n;
        while (i > 0 && src[i-1] == ' ') --i;
        std::memcpy(dst, src, i);
        dst[i] = '\0';
    }

    // Per-type parse methods
    void parse_system_event(const uint8_t* d, uint16_t len);
    void parse_stock_directory(const uint8_t* d, uint16_t len);
    void parse_stock_trading_action(const uint8_t* d, uint16_t len);
    void parse_reg_sho(const uint8_t* d, uint16_t len);
    void parse_add_order(const uint8_t* d, uint16_t len);
    void parse_add_order_mpid(const uint8_t* d, uint16_t len);
    void parse_order_executed(const uint8_t* d, uint16_t len);
    void parse_order_executed_with_price(const uint8_t* d, uint16_t len);
    void parse_order_cancel(const uint8_t* d, uint16_t len);
    void parse_order_delete(const uint8_t* d, uint16_t len);
    void parse_order_replace(const uint8_t* d, uint16_t len);
    void parse_trade(const uint8_t* d, uint16_t len);
    void parse_cross_trade(const uint8_t* d, uint16_t len);
    void parse_broken_trade(const uint8_t* d, uint16_t len);
    void parse_noii(const uint8_t* d, uint16_t len);
    void parse_rpii(const uint8_t* d, uint16_t len);
    void parse_direct_listing(const uint8_t* d, uint16_t len);

    // Handler storage
    SystemEventHandler            h_system_event_;
    StockDirectoryHandler         h_stock_dir_;
    StockTradingActionHandler     h_trading_action_;
    RegSHORestrictionHandler      h_reg_sho_;
    AddOrderHandler               h_add_order_;
    AddOrderMPIDHandler           h_add_order_mpid_;
    OrderExecutedHandler          h_executed_;
    OrderExecutedWithPriceHandler h_exec_price_;
    OrderCancelHandler            h_cancel_;
    OrderDeleteHandler            h_delete_;
    OrderReplaceHandler           h_replace_;
    TradeHandler                  h_trade_;
    CrossTradeHandler             h_cross_trade_;
    BrokenTradeHandler            h_broken_trade_;
    NOIIHandler                   h_noii_;
    RPIIHandler                   h_rpii_;
    DirectListingHandler          h_direct_listing_;

    ParseStats stats_;
};

} // namespace itch
