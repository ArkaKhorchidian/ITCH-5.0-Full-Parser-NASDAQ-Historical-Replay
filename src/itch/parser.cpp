// src/itch/parser.cpp
// ITCH 5.0 binary message parser implementation.
//
// All byte-order conversions happen here. Handlers receive host-byte-order
// structs; no further byte swapping is needed downstream.
//
// Every multi-byte field is explicitly converted:
//   uint16_t: __builtin_bswap16
//   uint32_t: __builtin_bswap32
//   uint64_t: __builtin_bswap64
//   6-byte timestamp: parse_timestamp() byte-by-byte

#include "itch/parser.hpp"
#include "itch/protocol.hpp"
#include "itch/fields.hpp"
#include "util/timestamp.hpp"

#include <cstring>
#include <cassert>

namespace itch {

// ---------------------------------------------------------------------------
// Macro helpers for field extraction with byte-swap
// ---------------------------------------------------------------------------
#define BSWAP16(field) __builtin_bswap16(field)
#define BSWAP32(field) __builtin_bswap32(field)
#define BSWAP64_P(ptr) parse_uint64_be(ptr)

// ---------------------------------------------------------------------------
// parse_message: main dispatch method
// ---------------------------------------------------------------------------
bool Parser::parse_message(const uint8_t* msg_data, uint16_t msg_len) {
    if (!msg_data || msg_len == 0) {
        ++stats_.truncated_messages;
        return false;
    }

    ++stats_.total_messages;
    const char msg_type = static_cast<char>(msg_data[0]);

    switch (msg_type) {
        case msg_type::SystemEvent:
            parse_system_event(msg_data, msg_len);
            break;
        case msg_type::StockDirectory:
            parse_stock_directory(msg_data, msg_len);
            break;
        case msg_type::StockTradingAction:
            parse_stock_trading_action(msg_data, msg_len);
            break;
        case msg_type::RegSHORestriction:
            parse_reg_sho(msg_data, msg_len);
            break;
        case msg_type::AddOrder:
            parse_add_order(msg_data, msg_len);
            break;
        case msg_type::AddOrderMPID:
            parse_add_order_mpid(msg_data, msg_len);
            break;
        case msg_type::OrderExecuted:
            parse_order_executed(msg_data, msg_len);
            break;
        case msg_type::OrderExecutedWithPrice:
            parse_order_executed_with_price(msg_data, msg_len);
            break;
        case msg_type::OrderCancel:
            parse_order_cancel(msg_data, msg_len);
            break;
        case msg_type::OrderDelete:
            parse_order_delete(msg_data, msg_len);
            break;
        case msg_type::OrderReplace:
            parse_order_replace(msg_data, msg_len);
            break;
        case msg_type::Trade:
            parse_trade(msg_data, msg_len);
            break;
        case msg_type::CrossTrade:
            parse_cross_trade(msg_data, msg_len);
            break;
        case msg_type::BrokenTrade:
            parse_broken_trade(msg_data, msg_len);
            break;
        case msg_type::NOII:
            parse_noii(msg_data, msg_len);
            break;
        case msg_type::RPII:
            parse_rpii(msg_data, msg_len);
            break;
        case msg_type::DirectListingWithCapitalRaise:
            parse_direct_listing(msg_data, msg_len);
            break;
        default:
            ++stats_.other;
            break;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Section 4.1 — System Event (12 bytes)
// ---------------------------------------------------------------------------
void Parser::parse_system_event(const uint8_t* d, uint16_t len) {
    if (len < sizeof(SystemEventMessage)) {
        ++stats_.truncated_messages;
        return;
    }
    ++stats_.system_events;
    if (!h_system_event_) return;

    const auto* raw = reinterpret_cast<const SystemEventMessage*>(d);
    ParsedSystemEvent out{};
    out.timestamp_ns  = parse_timestamp(raw->timestamp);
    out.stock_locate  = BSWAP16(raw->stock_locate);
    out.event_code    = raw->event_code;
    h_system_event_(out);
}

// ---------------------------------------------------------------------------
// Section 4.2 — Stock Directory (39 bytes)
// ---------------------------------------------------------------------------
void Parser::parse_stock_directory(const uint8_t* d, uint16_t len) {
    if (len < sizeof(StockDirectoryMessage)) {
        ++stats_.truncated_messages;
        return;
    }
    ++stats_.stock_directory;
    if (!h_stock_dir_) return;

    const auto* raw = reinterpret_cast<const StockDirectoryMessage*>(d);
    ParsedStockDirectory out{};
    out.timestamp_ns           = parse_timestamp(raw->timestamp);
    out.stock_locate           = BSWAP16(raw->stock_locate);
    copy_stock(out.stock, raw->stock, 8);
    out.market_category        = raw->market_category;
    out.financial_status       = raw->financial_status;
    out.round_lot_size         = BSWAP32(raw->round_lot_size);
    out.round_lots_only        = raw->round_lots_only;
    out.issue_classification   = raw->issue_classification;
    out.issue_sub_type[0]      = raw->issue_sub_type[0];
    out.issue_sub_type[1]      = raw->issue_sub_type[1];
    out.issue_sub_type[2]      = '\0';
    out.authenticity           = raw->authenticity;
    out.short_sale_threshold   = raw->short_sale_threshold;
    out.ipo_flag               = raw->ipo_flag;
    out.luld_reference_price_tier = raw->luld_reference_price_tier;
    out.etp_flag               = raw->etp_flag;
    out.etp_leverage_factor    = BSWAP32(raw->etp_leverage_factor);
    out.inverse_indicator      = raw->inverse_indicator;
    h_stock_dir_(out);
}

// ---------------------------------------------------------------------------
// Section 4.3 — Stock Trading Action (25 bytes)
// ---------------------------------------------------------------------------
void Parser::parse_stock_trading_action(const uint8_t* d, uint16_t len) {
    if (len < sizeof(StockTradingActionMessage)) {
        ++stats_.truncated_messages;
        return;
    }
    ++stats_.trading_actions;
    if (!h_trading_action_) return;

    const auto* raw = reinterpret_cast<const StockTradingActionMessage*>(d);
    ParsedStockTradingAction out{};
    out.timestamp_ns  = parse_timestamp(raw->timestamp);
    out.stock_locate  = BSWAP16(raw->stock_locate);
    copy_stock(out.stock, raw->stock, 8);
    out.trading_state = raw->trading_state;
    out.reason[0] = raw->reason[0];
    out.reason[1] = raw->reason[1];
    out.reason[2] = raw->reason[2];
    out.reason[3] = raw->reason[3];
    out.reason[4] = '\0';
    h_trading_action_(out);
}

// ---------------------------------------------------------------------------
// Section 4.4 — Reg SHO Restriction (20 bytes)
// ---------------------------------------------------------------------------
void Parser::parse_reg_sho(const uint8_t* d, uint16_t len) {
    if (len < sizeof(RegSHORestrictionMessage)) {
        ++stats_.truncated_messages;
        return;
    }
    if (!h_reg_sho_) return;

    const auto* raw = reinterpret_cast<const RegSHORestrictionMessage*>(d);
    ParsedRegSHORestriction out{};
    out.timestamp_ns  = parse_timestamp(raw->timestamp);
    out.stock_locate  = BSWAP16(raw->stock_locate);
    copy_stock(out.stock, raw->stock, 8);
    out.reg_sho_action = raw->reg_sho_action;
    h_reg_sho_(out);
}

// ---------------------------------------------------------------------------
// Section 4.10 — Add Order (36 bytes)
// Byte-order critical fields: stock_locate, order_ref_number, shares, price
// ---------------------------------------------------------------------------
void Parser::parse_add_order(const uint8_t* d, uint16_t len) {
    if (len < sizeof(AddOrderMessage)) {
        ++stats_.truncated_messages;
        return;
    }
    ++stats_.add_orders;
    if (!h_add_order_) return;

    const auto* raw = reinterpret_cast<const AddOrderMessage*>(d);
    ParsedAddOrder out{};
    out.timestamp_ns     = parse_timestamp(raw->timestamp);
    out.stock_locate     = BSWAP16(raw->stock_locate);
    // order_ref_number is uint64 at a potentially unaligned address — use memcpy
    out.order_ref_number = BSWAP64_P(&raw->order_ref_number);
    out.buy_sell         = raw->buy_sell;
    out.shares           = BSWAP32(raw->shares);
    copy_stock(out.stock, raw->stock, 8);
    out.price            = BSWAP32(raw->price);
    h_add_order_(out);
}

// ---------------------------------------------------------------------------
// Section 4.11 — Add Order with MPID (40 bytes)
// ---------------------------------------------------------------------------
void Parser::parse_add_order_mpid(const uint8_t* d, uint16_t len) {
    if (len < sizeof(AddOrderMPIDMessage)) {
        ++stats_.truncated_messages;
        return;
    }
    ++stats_.add_orders_mpid;
    if (!h_add_order_mpid_) return;

    const auto* raw = reinterpret_cast<const AddOrderMPIDMessage*>(d);
    ParsedAddOrderMPID out{};
    out.timestamp_ns     = parse_timestamp(raw->timestamp);
    out.stock_locate     = BSWAP16(raw->stock_locate);
    out.order_ref_number = BSWAP64_P(&raw->order_ref_number);
    out.buy_sell         = raw->buy_sell;
    out.shares           = BSWAP32(raw->shares);
    copy_stock(out.stock, raw->stock, 8);
    out.price            = BSWAP32(raw->price);
    out.attribution[0]   = raw->attribution[0];
    out.attribution[1]   = raw->attribution[1];
    out.attribution[2]   = raw->attribution[2];
    out.attribution[3]   = raw->attribution[3];
    out.attribution[4]   = '\0';
    h_add_order_mpid_(out);
}

// ---------------------------------------------------------------------------
// Section 4.12 — Order Executed (31 bytes)
// ---------------------------------------------------------------------------
void Parser::parse_order_executed(const uint8_t* d, uint16_t len) {
    if (len < sizeof(OrderExecutedMessage)) {
        ++stats_.truncated_messages;
        return;
    }
    ++stats_.order_executed;
    if (!h_executed_) return;

    const auto* raw = reinterpret_cast<const OrderExecutedMessage*>(d);
    ParsedOrderExecuted out{};
    out.timestamp_ns     = parse_timestamp(raw->timestamp);
    out.stock_locate     = BSWAP16(raw->stock_locate);
    out.order_ref_number = BSWAP64_P(&raw->order_ref_number);
    out.executed_shares  = BSWAP32(raw->executed_shares);
    out.match_number     = BSWAP64_P(&raw->match_number);
    h_executed_(out);
}

// ---------------------------------------------------------------------------
// Section 4.13 — Order Executed with Price (36 bytes)
// ---------------------------------------------------------------------------
void Parser::parse_order_executed_with_price(const uint8_t* d, uint16_t len) {
    if (len < sizeof(OrderExecutedWithPriceMessage)) {
        ++stats_.truncated_messages;
        return;
    }
    ++stats_.order_executed_price;
    if (!h_exec_price_) return;

    const auto* raw = reinterpret_cast<const OrderExecutedWithPriceMessage*>(d);
    ParsedOrderExecutedWithPrice out{};
    out.timestamp_ns     = parse_timestamp(raw->timestamp);
    out.stock_locate     = BSWAP16(raw->stock_locate);
    out.order_ref_number = BSWAP64_P(&raw->order_ref_number);
    out.executed_shares  = BSWAP32(raw->executed_shares);
    out.match_number     = BSWAP64_P(&raw->match_number);
    out.printable        = raw->printable;
    out.execution_price  = BSWAP32(raw->execution_price);
    h_exec_price_(out);
}

// ---------------------------------------------------------------------------
// Section 4.14 — Order Cancel (23 bytes)
// ---------------------------------------------------------------------------
void Parser::parse_order_cancel(const uint8_t* d, uint16_t len) {
    if (len < sizeof(OrderCancelMessage)) {
        ++stats_.truncated_messages;
        return;
    }
    ++stats_.order_cancel;
    if (!h_cancel_) return;

    const auto* raw = reinterpret_cast<const OrderCancelMessage*>(d);
    ParsedOrderCancel out{};
    out.timestamp_ns     = parse_timestamp(raw->timestamp);
    out.stock_locate     = BSWAP16(raw->stock_locate);
    out.order_ref_number = BSWAP64_P(&raw->order_ref_number);
    out.cancelled_shares = BSWAP32(raw->cancelled_shares);
    h_cancel_(out);
}

// ---------------------------------------------------------------------------
// Section 4.15 — Order Delete (19 bytes)
// ---------------------------------------------------------------------------
void Parser::parse_order_delete(const uint8_t* d, uint16_t len) {
    if (len < sizeof(OrderDeleteMessage)) {
        ++stats_.truncated_messages;
        return;
    }
    ++stats_.order_delete;
    if (!h_delete_) return;

    const auto* raw = reinterpret_cast<const OrderDeleteMessage*>(d);
    ParsedOrderDelete out{};
    out.timestamp_ns     = parse_timestamp(raw->timestamp);
    out.stock_locate     = BSWAP16(raw->stock_locate);
    out.order_ref_number = BSWAP64_P(&raw->order_ref_number);
    h_delete_(out);
}

// ---------------------------------------------------------------------------
// Section 4.16 — Order Replace (35 bytes)
// ---------------------------------------------------------------------------
void Parser::parse_order_replace(const uint8_t* d, uint16_t len) {
    if (len < sizeof(OrderReplaceMessage)) {
        ++stats_.truncated_messages;
        return;
    }
    ++stats_.order_replace;
    if (!h_replace_) return;

    const auto* raw = reinterpret_cast<const OrderReplaceMessage*>(d);
    ParsedOrderReplace out{};
    out.timestamp_ns              = parse_timestamp(raw->timestamp);
    out.stock_locate              = BSWAP16(raw->stock_locate);
    out.original_order_ref_number = BSWAP64_P(&raw->original_order_ref_number);
    out.new_order_ref_number      = BSWAP64_P(&raw->new_order_ref_number);
    out.shares                    = BSWAP32(raw->shares);
    out.price                     = BSWAP32(raw->price);
    h_replace_(out);
}

// ---------------------------------------------------------------------------
// Section 4.17 — Trade (44 bytes)
// ---------------------------------------------------------------------------
void Parser::parse_trade(const uint8_t* d, uint16_t len) {
    if (len < sizeof(TradeMessage)) {
        ++stats_.truncated_messages;
        return;
    }
    ++stats_.trades;
    if (!h_trade_) return;

    const auto* raw = reinterpret_cast<const TradeMessage*>(d);
    ParsedTrade out{};
    out.timestamp_ns     = parse_timestamp(raw->timestamp);
    out.stock_locate     = BSWAP16(raw->stock_locate);
    out.order_ref_number = BSWAP64_P(&raw->order_ref_number);
    out.buy_sell         = raw->buy_sell;
    out.shares           = BSWAP32(raw->shares);
    copy_stock(out.stock, raw->stock, 8);
    out.price            = BSWAP32(raw->price);
    out.match_number     = BSWAP64_P(&raw->match_number);
    h_trade_(out);
}

// ---------------------------------------------------------------------------
// Section 4.18 — Cross Trade (40 bytes)
// ---------------------------------------------------------------------------
void Parser::parse_cross_trade(const uint8_t* d, uint16_t len) {
    if (len < sizeof(CrossTradeMessage)) {
        ++stats_.truncated_messages;
        return;
    }
    ++stats_.cross_trades;
    if (!h_cross_trade_) return;

    const auto* raw = reinterpret_cast<const CrossTradeMessage*>(d);
    ParsedCrossTrade out{};
    out.timestamp_ns  = parse_timestamp(raw->timestamp);
    out.stock_locate  = BSWAP16(raw->stock_locate);
    out.shares        = BSWAP64_P(&raw->shares);
    copy_stock(out.stock, raw->stock, 8);
    out.cross_price   = BSWAP32(raw->cross_price);
    out.match_number  = BSWAP64_P(&raw->match_number);
    out.cross_type    = raw->cross_type;
    h_cross_trade_(out);
}

// ---------------------------------------------------------------------------
// Section 4.19 — Broken Trade (19 bytes)
// ---------------------------------------------------------------------------
void Parser::parse_broken_trade(const uint8_t* d, uint16_t len) {
    if (len < sizeof(BrokenTradeMessage)) {
        ++stats_.truncated_messages;
        return;
    }
    ++stats_.broken_trades;
    if (!h_broken_trade_) return;

    const auto* raw = reinterpret_cast<const BrokenTradeMessage*>(d);
    ParsedBrokenTrade out{};
    out.timestamp_ns  = parse_timestamp(raw->timestamp);
    out.stock_locate  = BSWAP16(raw->stock_locate);
    out.match_number  = BSWAP64_P(&raw->match_number);
    h_broken_trade_(out);
}

// ---------------------------------------------------------------------------
// Section 4.20 — NOII (50 bytes)
// ---------------------------------------------------------------------------
void Parser::parse_noii(const uint8_t* d, uint16_t len) {
    if (len < sizeof(NOIIMessage)) {
        ++stats_.truncated_messages;
        return;
    }
    ++stats_.noii;
    if (!h_noii_) return;

    const auto* raw = reinterpret_cast<const NOIIMessage*>(d);
    ParsedNOII out{};
    out.timestamp_ns            = parse_timestamp(raw->timestamp);
    out.stock_locate            = BSWAP16(raw->stock_locate);
    out.paired_shares           = BSWAP64_P(&raw->paired_shares);
    out.imbalance_shares        = BSWAP64_P(&raw->imbalance_shares);
    out.imbalance_direction     = raw->imbalance_direction;
    copy_stock(out.stock, raw->stock, 8);
    out.far_price               = BSWAP32(raw->far_price);
    out.near_price              = BSWAP32(raw->near_price);
    out.current_reference_price = BSWAP32(raw->current_reference_price);
    out.cross_type              = raw->cross_type;
    out.price_variation_indicator = raw->price_variation_indicator;
    h_noii_(out);
}

// ---------------------------------------------------------------------------
// Section 4.21 — RPII / Retail Price Improvement Indicator (20 bytes)
// ---------------------------------------------------------------------------
void Parser::parse_rpii(const uint8_t* d, uint16_t len) {
    if (len < sizeof(RPIIMessage)) {
        ++stats_.truncated_messages;
        return;
    }
    ++stats_.rpii;
    if (!h_rpii_) return;

    const auto* raw = reinterpret_cast<const RPIIMessage*>(d);
    ParsedRPII out{};
    out.timestamp_ns  = parse_timestamp(raw->timestamp);
    out.stock_locate  = BSWAP16(raw->stock_locate);
    copy_stock(out.stock, raw->stock, 8);
    out.interest_flag = raw->interest_flag;
    h_rpii_(out);
}

// ---------------------------------------------------------------------------
// Section 4.22 — Direct Listing with Capital Raise (48 bytes)
// ---------------------------------------------------------------------------
void Parser::parse_direct_listing(const uint8_t* d, uint16_t len) {
    if (len < sizeof(DirectListingWithCapitalRaiseMessage)) {
        ++stats_.truncated_messages;
        return;
    }
    ++stats_.direct_listing;
    if (!h_direct_listing_) return;

    const auto* raw = reinterpret_cast<const DirectListingWithCapitalRaiseMessage*>(d);
    ParsedDirectListing out{};
    out.timestamp_ns               = parse_timestamp(raw->timestamp);
    out.stock_locate               = BSWAP16(raw->stock_locate);
    copy_stock(out.stock, raw->stock, 8);
    out.open_eligibility_status    = raw->open_eligibility_status;
    out.minimum_allowed_price      = BSWAP32(raw->minimum_allowed_price);
    out.maximum_allowed_price      = BSWAP32(raw->maximum_allowed_price);
    out.near_execution_price       = BSWAP32(raw->near_execution_price);
    out.near_execution_time        = BSWAP64_P(&raw->near_execution_time);
    out.lower_price_range_collar   = BSWAP32(raw->lower_price_range_collar);
    out.upper_price_range_collar   = BSWAP32(raw->upper_price_range_collar);
    h_direct_listing_(out);
}

} // namespace itch
