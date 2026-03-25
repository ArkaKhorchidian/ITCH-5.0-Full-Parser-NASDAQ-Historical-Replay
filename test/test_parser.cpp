// test/test_parser.cpp
// Parser correctness tests.
//
// Tests:
//   1. Byte-order conversion for all multi-byte fields
//   2. 6-byte timestamp parsing
//   3. Price fixed-point representation
//   4. All message types parsed from hand-crafted binary
//   5. Message length validation (truncated messages rejected)
//   6. Unknown message type handling

#include <gtest/gtest.h>
#include "itch/parser.hpp"
#include "itch/protocol.hpp"
#include "itch/fields.hpp"
#include "util/timestamp.hpp"

#include <cstring>
#include <vector>
#include <arpa/inet.h>

using namespace itch;

// ---------------------------------------------------------------------------
// Helper: build a raw ITCH message byte buffer for testing
// All multi-byte fields must be written in big-endian order.
// ---------------------------------------------------------------------------

static void write_be16(uint8_t* buf, uint16_t val) {
    buf[0] = (val >> 8) & 0xFF;
    buf[1] = (val >> 0) & 0xFF;
}

static void write_be32(uint8_t* buf, uint32_t val) {
    buf[0] = (val >> 24) & 0xFF;
    buf[1] = (val >> 16) & 0xFF;
    buf[2] = (val >>  8) & 0xFF;
    buf[3] = (val >>  0) & 0xFF;
}

static void write_be64(uint8_t* buf, uint64_t val) {
    buf[0] = (val >> 56) & 0xFF;
    buf[1] = (val >> 48) & 0xFF;
    buf[2] = (val >> 40) & 0xFF;
    buf[3] = (val >> 32) & 0xFF;
    buf[4] = (val >> 24) & 0xFF;
    buf[5] = (val >> 16) & 0xFF;
    buf[6] = (val >>  8) & 0xFF;
    buf[7] = (val >>  0) & 0xFF;
}

static void write_ts(uint8_t* buf, uint64_t ns) {
    // 6-byte big-endian timestamp
    buf[0] = (ns >> 40) & 0xFF;
    buf[1] = (ns >> 32) & 0xFF;
    buf[2] = (ns >> 24) & 0xFF;
    buf[3] = (ns >> 16) & 0xFF;
    buf[4] = (ns >>  8) & 0xFF;
    buf[5] = (ns >>  0) & 0xFF;
}

// ---------------------------------------------------------------------------
// Test: 6-byte timestamp parsing
// ---------------------------------------------------------------------------
TEST(TimestampTest, ParseAllZero) {
    uint8_t ts[6] = {0, 0, 0, 0, 0, 0};
    EXPECT_EQ(parse_timestamp(ts), 0ULL);
}

TEST(TimestampTest, ParseSimple) {
    // 9:30 AM = 9*3600*1e9 + 30*60*1e9 = 34200000000000 ns
    uint64_t expected = 34200ULL * 1'000'000'000ULL;
    uint8_t ts[6];
    write_ts(ts, expected);
    EXPECT_EQ(parse_timestamp(ts), expected);
}

TEST(TimestampTest, ParseMaxValue) {
    // 2^48 - 1
    uint64_t max_val = (1ULL << 48) - 1;
    uint8_t ts[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    EXPECT_EQ(parse_timestamp(ts), max_val);
}

TEST(TimestampTest, ByteOrder) {
    // Test that bytes are in the right order: ts[0] is MSB
    uint8_t ts[6] = {0x00, 0x00, 0x00, 0x01, 0x00, 0x00};
    // = 0x000000010000 = 65536
    EXPECT_EQ(parse_timestamp(ts), 65536ULL);
}

TEST(TimestampTest, Format) {
    uint64_t ns = ts::session::MARKET_OPEN;
    std::string s = ts::format(ns);
    EXPECT_EQ(s.substr(0, 8), "09:30:00");
}

// ---------------------------------------------------------------------------
// Test: Price fixed-point representation
// ---------------------------------------------------------------------------
TEST(PriceTest, FixedPoint) {
    // Raw 1500000 = $150.0000
    uint32_t raw = 1500000;
    EXPECT_DOUBLE_EQ(price::to_double(raw), 150.0);
}

TEST(PriceTest, SmallPrice) {
    // Raw 10001 = $1.0001
    uint32_t raw = 10001;
    EXPECT_NEAR(price::to_double(raw), 1.0001, 1e-6);
}

TEST(PriceTest, SpreadBps) {
    // bid = $100.00 (raw 1000000), ask = $100.01 (raw 1000100)
    int64_t bid = 1000000;
    int64_t ask = 1000100;
    double spd = price::spread_bps(bid, ask);
    // spread = 100/1000050 * 10000 ≈ 1.0 bps
    EXPECT_NEAR(spd, 1.0, 0.01);
}

// ---------------------------------------------------------------------------
// Test: SystemEvent message
// ---------------------------------------------------------------------------
TEST(ParserTest, SystemEvent) {
    uint8_t buf[12] = {};
    buf[0] = 'S';             // msg_type
    write_be16(buf + 1, 0);  // stock_locate = 0
    write_be16(buf + 3, 0);  // tracking_number
    write_ts(buf + 5, 34200000000000ULL);  // 9:30 AM
    buf[11] = 'Q';            // event_code = StartMarketHours

    Parser parser;
    ParsedSystemEvent out{};
    bool called = false;

    parser.on_system_event([&](const ParsedSystemEvent& msg) {
        out = msg;
        called = true;
    });

    bool ok = parser.parse_message(buf, 12);
    EXPECT_TRUE(ok);
    EXPECT_TRUE(called);
    EXPECT_EQ(out.timestamp_ns, 34200000000000ULL);
    EXPECT_EQ(out.stock_locate, 0);
    EXPECT_EQ(out.event_code, 'Q');
}

// ---------------------------------------------------------------------------
// Test: StockDirectory message
// ---------------------------------------------------------------------------
TEST(ParserTest, StockDirectory) {
    uint8_t buf[39] = {};
    buf[0] = 'R';
    write_be16(buf + 1, 42);   // stock_locate = 42
    write_be16(buf + 3, 0);    // tracking
    write_ts(buf + 5, 1000000ULL);
    // stock[8] at offset 11: "AAPL    "
    memcpy(buf + 11, "AAPL    ", 8);
    buf[19] = 'Q';             // market_category
    buf[20] = 'N';             // financial_status
    write_be32(buf + 21, 100); // round_lot_size
    buf[25] = 'N';             // round_lots_only
    buf[26] = 'Q';             // issue_classification
    buf[27] = 'S';             // issue_sub_type[0]
    buf[28] = 'P';             // issue_sub_type[1]
    buf[29] = 'P';             // authenticity
    buf[30] = 'N';             // short_sale_threshold
    buf[31] = 'N';             // ipo_flag
    buf[32] = '1';             // luld_reference_price_tier
    buf[33] = 'N';             // etp_flag
    write_be32(buf + 34, 0);   // etp_leverage_factor
    buf[38] = 'N';             // inverse_indicator

    Parser parser;
    ParsedStockDirectory out{};
    bool called = false;

    parser.on_stock_directory([&](const ParsedStockDirectory& msg) {
        out = msg;
        called = true;
    });

    parser.parse_message(buf, 39);
    EXPECT_TRUE(called);
    EXPECT_EQ(out.stock_locate, 42);
    EXPECT_STREQ(out.stock, "AAPL");
    EXPECT_EQ(out.market_category, 'Q');
    EXPECT_EQ(out.round_lot_size, 100u);
}

// ---------------------------------------------------------------------------
// Test: AddOrder message — verify byte-order conversion
// ---------------------------------------------------------------------------
TEST(ParserTest, AddOrder_ByteOrder) {
    // Build a valid 36-byte AddOrder message in big-endian
    uint8_t buf[36] = {};
    buf[0] = 'A';
    write_be16(buf + 1,  1234);          // stock_locate
    write_be16(buf + 3,  0);             // tracking
    write_ts(buf + 5, 36000000000000ULL); // 10:00 AM
    write_be64(buf + 11, 0xDEADBEEF00000001ULL);  // order_ref_number
    buf[19] = 'B';                        // buy_sell
    write_be32(buf + 20, 500);            // shares
    memcpy(buf + 24, "AAPL    ", 8);     // stock
    write_be32(buf + 32, 1750000);       // price = $175.0000

    Parser parser;
    ParsedAddOrder out{};
    bool called = false;

    parser.on_add_order([&](const ParsedAddOrder& msg) {
        out = msg;
        called = true;
    });

    parser.parse_message(buf, 36);
    EXPECT_TRUE(called);
    EXPECT_EQ(out.stock_locate,     1234);
    EXPECT_EQ(out.timestamp_ns,     36000000000000ULL);
    EXPECT_EQ(out.order_ref_number, 0xDEADBEEF00000001ULL);
    EXPECT_EQ(out.buy_sell,         'B');
    EXPECT_EQ(out.shares,           500u);
    EXPECT_STREQ(out.stock,         "AAPL");
    EXPECT_EQ(out.price,            1750000u);

    // Verify price: 1750000 / 10000.0 = $175.00
    EXPECT_DOUBLE_EQ(price::to_double(out.price), 175.0);
}

// ---------------------------------------------------------------------------
// Test: OrderExecuted message
// ---------------------------------------------------------------------------
TEST(ParserTest, OrderExecuted) {
    uint8_t buf[31] = {};
    buf[0] = 'E';
    write_be16(buf + 1, 99);
    write_be16(buf + 3, 0);
    write_ts(buf + 5, 100ULL);
    write_be64(buf + 11, 0xABCDEF0123456789ULL);
    write_be32(buf + 19, 200);
    write_be64(buf + 23, 0x111122223333ULL);

    Parser parser;
    ParsedOrderExecuted out{};
    bool called = false;

    parser.on_order_executed([&](const ParsedOrderExecuted& msg) {
        out = msg;
        called = true;
    });

    parser.parse_message(buf, 31);
    EXPECT_TRUE(called);
    EXPECT_EQ(out.stock_locate,     99);
    EXPECT_EQ(out.order_ref_number, 0xABCDEF0123456789ULL);
    EXPECT_EQ(out.executed_shares,  200u);
    EXPECT_EQ(out.match_number,     0x111122223333ULL);
}

// ---------------------------------------------------------------------------
// Test: OrderDelete message
// ---------------------------------------------------------------------------
TEST(ParserTest, OrderDelete) {
    uint8_t buf[19] = {};
    buf[0] = 'D';
    write_be16(buf + 1, 5);
    write_be16(buf + 3, 0);
    write_ts(buf + 5, 200ULL);
    write_be64(buf + 11, 0x1234567890ABCDEFULL);

    Parser parser;
    ParsedOrderDelete out{};
    bool called = false;

    parser.on_order_delete([&](const ParsedOrderDelete& msg) {
        out = msg;
        called = true;
    });

    parser.parse_message(buf, 19);
    EXPECT_TRUE(called);
    EXPECT_EQ(out.order_ref_number, 0x1234567890ABCDEFULL);
}

// ---------------------------------------------------------------------------
// Test: OrderReplace message
// ---------------------------------------------------------------------------
TEST(ParserTest, OrderReplace) {
    uint8_t buf[35] = {};
    buf[0] = 'U';
    write_be16(buf + 1, 7);
    write_be16(buf + 3, 0);
    write_ts(buf + 5, 300ULL);
    write_be64(buf + 11, 100ULL);  // original_order_ref
    write_be64(buf + 19, 200ULL);  // new_order_ref
    write_be32(buf + 27, 1000);    // shares
    write_be32(buf + 31, 2000000); // price = $200.0000

    Parser parser;
    ParsedOrderReplace out{};
    bool called = false;

    parser.on_order_replace([&](const ParsedOrderReplace& msg) {
        out = msg;
        called = true;
    });

    parser.parse_message(buf, 35);
    EXPECT_TRUE(called);
    EXPECT_EQ(out.original_order_ref_number, 100ULL);
    EXPECT_EQ(out.new_order_ref_number,      200ULL);
    EXPECT_EQ(out.shares, 1000u);
    EXPECT_EQ(out.price,  2000000u);
    EXPECT_DOUBLE_EQ(price::to_double(out.price), 200.0);
}

// ---------------------------------------------------------------------------
// Test: Trade message
// ---------------------------------------------------------------------------
TEST(ParserTest, Trade) {
    uint8_t buf[44] = {};
    buf[0] = 'P';
    write_be16(buf + 1, 10);
    write_be16(buf + 3, 0);
    write_ts(buf + 5, 400ULL);
    write_be64(buf + 11, 9999ULL);   // order_ref_number
    buf[19] = 'S';                    // sell
    write_be32(buf + 20, 300);       // shares
    memcpy(buf + 24, "MSFT    ", 8); // stock
    write_be32(buf + 32, 3000000);   // price = $300.0000
    write_be64(buf + 36, 55555ULL);  // match_number

    Parser parser;
    ParsedTrade out{};
    bool called = false;

    parser.on_trade([&](const ParsedTrade& msg) {
        out = msg;
        called = true;
    });

    parser.parse_message(buf, 44);
    EXPECT_TRUE(called);
    EXPECT_EQ(out.buy_sell, 'S');
    EXPECT_EQ(out.shares, 300u);
    EXPECT_STREQ(out.stock, "MSFT");
    EXPECT_DOUBLE_EQ(price::to_double(out.price), 300.0);
    EXPECT_EQ(out.match_number, 55555ULL);
}

// ---------------------------------------------------------------------------
// Test: Truncated message is rejected gracefully
// ---------------------------------------------------------------------------
TEST(ParserTest, TruncatedAddOrder) {
    uint8_t buf[10] = {};  // Too short for AddOrder (needs 36)
    buf[0] = 'A';

    Parser parser;
    bool called = false;
    parser.on_add_order([&](const ParsedAddOrder&) { called = true; });

    bool ok = parser.parse_message(buf, 10);
    EXPECT_TRUE(ok);       // parse_message returns true (didn't crash)
    EXPECT_FALSE(called);  // handler was not called
    EXPECT_EQ(parser.stats().truncated_messages, 1u);
}

// ---------------------------------------------------------------------------
// Test: Unknown message type doesn't crash
// ---------------------------------------------------------------------------
TEST(ParserTest, UnknownMessageType) {
    uint8_t buf[20] = {};
    buf[0] = 'Z';  // Unknown type

    Parser parser;
    EXPECT_NO_THROW(parser.parse_message(buf, 20));
}

// ---------------------------------------------------------------------------
// Test: OrderCancel message
// ---------------------------------------------------------------------------
TEST(ParserTest, OrderCancel) {
    uint8_t buf[23] = {};
    buf[0] = 'X';
    write_be16(buf + 1, 3);
    write_be16(buf + 3, 0);
    write_ts(buf + 5, 500ULL);
    write_be64(buf + 11, 777ULL);
    write_be32(buf + 19, 50);

    Parser parser;
    ParsedOrderCancel out{};
    bool called = false;
    parser.on_order_cancel([&](const ParsedOrderCancel& msg) { out = msg; called = true; });
    parser.parse_message(buf, 23);
    EXPECT_TRUE(called);
    EXPECT_EQ(out.order_ref_number, 777ULL);
    EXPECT_EQ(out.cancelled_shares, 50u);
}

// ---------------------------------------------------------------------------
// Test: NOII message
// ---------------------------------------------------------------------------
TEST(ParserTest, NOII) {
    uint8_t buf[50] = {};
    buf[0] = 'I';
    write_be16(buf + 1, 0);
    write_be16(buf + 3, 0);
    write_ts(buf + 5, 600ULL);
    write_be64(buf + 11, 10000ULL);  // paired_shares
    write_be64(buf + 19, 5000ULL);   // imbalance_shares
    buf[27] = 'B';                    // imbalance_direction
    memcpy(buf + 28, "AAPL    ", 8);
    write_be32(buf + 36, 1760000);   // far_price = $176.0000
    write_be32(buf + 40, 1755000);   // near_price = $175.5000
    write_be32(buf + 44, 1752500);   // current_reference_price = $175.25
    buf[48] = 'O';                    // cross_type
    buf[49] = 'A';                    // price_variation_indicator

    Parser parser;
    ParsedNOII out{};
    bool called = false;
    parser.on_noii([&](const ParsedNOII& msg) { out = msg; called = true; });
    parser.parse_message(buf, 50);
    EXPECT_TRUE(called);
    EXPECT_EQ(out.paired_shares,    10000ULL);
    EXPECT_EQ(out.imbalance_shares, 5000ULL);
    EXPECT_EQ(out.imbalance_direction, 'B');
    EXPECT_NEAR(price::to_double(out.far_price),  176.0, 1e-6);
    EXPECT_NEAR(price::to_double(out.near_price), 175.5, 1e-6);
}

// ---------------------------------------------------------------------------
// Test: ParseStats accumulation
// ---------------------------------------------------------------------------
TEST(ParserTest, ParseStats) {
    Parser parser;

    // Build 3 AddOrder messages
    uint8_t add_buf[36] = {};
    add_buf[0] = 'A';
    write_be16(add_buf + 1, 1);
    write_be32(add_buf + 32, 100000);

    for (int i = 0; i < 3; ++i) {
        write_be64(add_buf + 11, (uint64_t)i + 1);
        parser.parse_message(add_buf, 36);
    }

    EXPECT_EQ(parser.stats().total_messages, 3u);
    EXPECT_EQ(parser.stats().add_orders, 3u);
}

int main(int argc, char** argv) {
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
