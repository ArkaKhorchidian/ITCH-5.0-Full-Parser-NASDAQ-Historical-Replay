// test/test_book_builder.cpp
// BookBuilder correctness tests.
//
// Tests:
//   1. Add orders at multiple price levels → verify depth
//   2. Partial execution → residual quantity correct
//   3. Full execution → order removed
//   4. Order cancel → quantity reduced
//   5. Order delete → order removed entirely
//   6. Order replace → old ref gone, new ref present
//   7. Book invariant: best_bid < best_ask at all times
//   8. Two-sided quote detection
//   9. Trade recording

#include <gtest/gtest.h>
#include "book/book_builder.hpp"
#include "itch/parser.hpp"

#include <climits>

using namespace itch;
using namespace itch::book;

// ---------------------------------------------------------------------------
// Helper: create a ParsedAddOrder
// ---------------------------------------------------------------------------
static ParsedAddOrder make_add(uint64_t ref, char side, uint32_t shares,
                                uint32_t price, uint16_t locate = 1,
                                uint64_t ts = 1000) {
    ParsedAddOrder msg{};
    msg.timestamp_ns     = ts;
    msg.stock_locate     = locate;
    msg.order_ref_number = ref;
    msg.buy_sell         = side;
    msg.shares           = shares;
    msg.price            = price;
    strncpy(msg.stock, "AAPL", 8);
    return msg;
}

static ParsedOrderExecuted make_exec(uint64_t ref, uint32_t shares,
                                      uint64_t match = 1, uint64_t ts = 2000) {
    ParsedOrderExecuted msg{};
    msg.timestamp_ns    = ts;
    msg.stock_locate    = 1;
    msg.order_ref_number = ref;
    msg.executed_shares = shares;
    msg.match_number    = match;
    return msg;
}

static ParsedOrderCancel make_cancel(uint64_t ref, uint32_t cancelled,
                                      uint64_t ts = 2000) {
    ParsedOrderCancel msg{};
    msg.timestamp_ns     = ts;
    msg.stock_locate     = 1;
    msg.order_ref_number = ref;
    msg.cancelled_shares = cancelled;
    return msg;
}

static ParsedOrderDelete make_delete(uint64_t ref, uint64_t ts = 2000) {
    ParsedOrderDelete msg{};
    msg.timestamp_ns     = ts;
    msg.stock_locate     = 1;
    msg.order_ref_number = ref;
    return msg;
}

static ParsedOrderReplace make_replace(uint64_t old_ref, uint64_t new_ref,
                                        uint32_t shares, uint32_t price,
                                        uint64_t ts = 3000) {
    ParsedOrderReplace msg{};
    msg.timestamp_ns              = ts;
    msg.stock_locate              = 1;
    msg.original_order_ref_number = old_ref;
    msg.new_order_ref_number      = new_ref;
    msg.shares                    = shares;
    msg.price                     = price;
    return msg;
}

// ---------------------------------------------------------------------------
// Test: Empty book
// ---------------------------------------------------------------------------
TEST(BookBuilderTest, EmptyBook) {
    BookBuilder book("AAPL");
    EXPECT_EQ(book.best_bid(), 0);
    EXPECT_EQ(book.best_ask(), INT64_MAX);
    EXPECT_FALSE(book.has_two_sided_quote());
    EXPECT_EQ(book.spread(), -1);
    EXPECT_EQ(book.order_count(), 0u);
}

// ---------------------------------------------------------------------------
// Test: Add single buy order
// ---------------------------------------------------------------------------
TEST(BookBuilderTest, SingleBuyOrder) {
    BookBuilder book("AAPL");
    book.on_add_order(make_add(1, 'B', 100, 1500000));  // $150.00

    EXPECT_EQ(book.best_bid(), 1500000);
    EXPECT_EQ(book.best_ask(), INT64_MAX);
    EXPECT_FALSE(book.has_two_sided_quote());
    EXPECT_EQ(book.order_count(), 1u);
}

// ---------------------------------------------------------------------------
// Test: Add single sell order
// ---------------------------------------------------------------------------
TEST(BookBuilderTest, SingleSellOrder) {
    BookBuilder book("AAPL");
    book.on_add_order(make_add(1, 'S', 100, 1500100));  // $150.01

    EXPECT_EQ(book.best_bid(), 0);
    EXPECT_EQ(book.best_ask(), 1500100);
    EXPECT_EQ(book.order_count(), 1u);
}

// ---------------------------------------------------------------------------
// Test: Two-sided book
// ---------------------------------------------------------------------------
TEST(BookBuilderTest, TwoSidedBook) {
    BookBuilder book("AAPL");
    book.on_add_order(make_add(1, 'B', 100, 1500000));  // bid $150.00
    book.on_add_order(make_add(2, 'S', 100, 1500100));  // ask $150.01

    EXPECT_TRUE(book.has_two_sided_quote());
    EXPECT_EQ(book.best_bid(), 1500000);
    EXPECT_EQ(book.best_ask(), 1500100);
    EXPECT_EQ(book.spread(), 100);  // $0.01 = 100 raw units
}

// ---------------------------------------------------------------------------
// Test: Multiple price levels — depth ordering
// ---------------------------------------------------------------------------
TEST(BookBuilderTest, DepthOrdering) {
    BookBuilder book("AAPL");

    // Add 3 bid levels: 150.00, 149.99, 149.98
    book.on_add_order(make_add(1, 'B', 100, 1500000, 1, 1000));
    book.on_add_order(make_add(2, 'B', 200, 1499900, 1, 1001));
    book.on_add_order(make_add(3, 'B', 300, 1499800, 1, 1002));

    // Add 3 ask levels: 150.01, 150.02, 150.03
    book.on_add_order(make_add(4, 'S', 100, 1500100, 1, 1003));
    book.on_add_order(make_add(5, 'S', 200, 1500200, 1, 1004));
    book.on_add_order(make_add(6, 'S', 300, 1500300, 1, 1005));

    // Check bid side is descending (best bid first)
    auto bids = book.bids(10);
    ASSERT_EQ(bids.size(), 3u);
    EXPECT_EQ(bids[0].price, 1500000);
    EXPECT_EQ(bids[1].price, 1499900);
    EXPECT_EQ(bids[2].price, 1499800);

    // Check ask side is ascending (best ask first)
    auto asks = book.asks(10);
    ASSERT_EQ(asks.size(), 3u);
    EXPECT_EQ(asks[0].price, 1500100);
    EXPECT_EQ(asks[1].price, 1500200);
    EXPECT_EQ(asks[2].price, 1500300);
}

// ---------------------------------------------------------------------------
// Test: Multiple orders at same price level
// ---------------------------------------------------------------------------
TEST(BookBuilderTest, SamePriceLevel) {
    BookBuilder book("AAPL");

    // 3 buy orders at $150.00
    book.on_add_order(make_add(1, 'B', 100, 1500000));
    book.on_add_order(make_add(2, 'B', 200, 1500000));
    book.on_add_order(make_add(3, 'B', 300, 1500000));

    auto bids = book.bids(1);
    ASSERT_EQ(bids.size(), 1u);
    EXPECT_EQ(bids[0].qty, 600u);          // 100+200+300
    EXPECT_EQ(bids[0].order_count, 3u);
    EXPECT_EQ(book.bid_level_count(), 1u);
}

// ---------------------------------------------------------------------------
// Test: Partial execution
// ---------------------------------------------------------------------------
TEST(BookBuilderTest, PartialExecution) {
    BookBuilder book("AAPL");
    book.on_add_order(make_add(1, 'B', 1000, 1500000));

    // Execute 300 shares
    book.on_order_executed(make_exec(1, 300));

    // 700 should remain
    const auto* order = book.find_order(1);
    ASSERT_NE(order, nullptr);
    EXPECT_EQ(order->shares, 700u);
    EXPECT_EQ(book.order_count(), 1u);

    auto bids = book.bids(1);
    EXPECT_EQ(bids[0].qty, 700u);
}

// ---------------------------------------------------------------------------
// Test: Full execution removes order
// ---------------------------------------------------------------------------
TEST(BookBuilderTest, FullExecution) {
    BookBuilder book("AAPL");
    book.on_add_order(make_add(1, 'B', 500, 1500000));

    // Execute all 500 shares
    book.on_order_executed(make_exec(1, 500));

    // Order should be gone
    EXPECT_EQ(book.find_order(1), nullptr);
    EXPECT_EQ(book.order_count(), 0u);
    EXPECT_TRUE(book.bids(1).empty());
}

// ---------------------------------------------------------------------------
// Test: Cancel reduces quantity
// ---------------------------------------------------------------------------
TEST(BookBuilderTest, PartialCancel) {
    BookBuilder book("AAPL");
    book.on_add_order(make_add(1, 'S', 800, 1500100));

    book.on_order_cancel(make_cancel(1, 300));

    const auto* order = book.find_order(1);
    ASSERT_NE(order, nullptr);
    EXPECT_EQ(order->shares, 500u);
}

// ---------------------------------------------------------------------------
// Test: Delete removes order entirely
// ---------------------------------------------------------------------------
TEST(BookBuilderTest, OrderDelete) {
    BookBuilder book("AAPL");
    book.on_add_order(make_add(1, 'B', 100, 1500000));
    book.on_add_order(make_add(2, 'B', 200, 1499900));

    book.on_order_delete(make_delete(1));

    EXPECT_EQ(book.find_order(1), nullptr);
    EXPECT_NE(book.find_order(2), nullptr);
    EXPECT_EQ(book.order_count(), 1u);
    EXPECT_EQ(book.best_bid(), 1499900);
}

// ---------------------------------------------------------------------------
// Test: Order replace — old ref gone, new ref present, same side
// ---------------------------------------------------------------------------
TEST(BookBuilderTest, OrderReplace) {
    BookBuilder book("AAPL");

    // Add bid at $150.00
    book.on_add_order(make_add(10, 'B', 100, 1500000));
    book.on_add_order(make_add(11, 'S', 100, 1500500));  // ask at $150.05

    // Replace order 10: new price $150.02, 200 shares
    book.on_order_replace(make_replace(10, 20, 200, 1500200));

    // Old ref should be gone
    EXPECT_EQ(book.find_order(10), nullptr);

    // New ref should exist
    const auto* new_order = book.find_order(20);
    ASSERT_NE(new_order, nullptr);
    EXPECT_EQ(new_order->shares, 200u);
    EXPECT_EQ(new_order->price,  1500200);
    EXPECT_EQ(new_order->side,   'B');  // Inherits side from old order

    // Best bid should be the new price
    EXPECT_EQ(book.best_bid(), 1500200);
}

// ---------------------------------------------------------------------------
// Test: Error on unknown order reference
// ---------------------------------------------------------------------------
TEST(BookBuilderTest, UnknownRefNumber) {
    BookBuilder book("AAPL");

    // Try to execute a non-existent order
    bool ok = book.on_order_executed(make_exec(9999, 100));
    EXPECT_FALSE(ok);
    EXPECT_EQ(book.error_count(), 1u);
}

// ---------------------------------------------------------------------------
// Test: TOI ratio
// ---------------------------------------------------------------------------
TEST(BookBuilderTest, TOIRatio) {
    BookBuilder book("AAPL");

    // Add 1000 shares
    book.on_add_order(make_add(1, 'B', 1000, 1500000));
    book.on_add_order(make_add(2, 'S', 1000, 1500100));

    // Execute 500 shares
    book.on_order_executed(make_exec(1, 500));

    // TOI = 500 / 2000 = 0.25 (both orders counted in add volume)
    EXPECT_NEAR(book.toi_ratio(), 0.25, 0.001);
}

// ---------------------------------------------------------------------------
// Test: Total bid/ask shares
// ---------------------------------------------------------------------------
TEST(BookBuilderTest, TotalShares) {
    BookBuilder book("AAPL");
    book.on_add_order(make_add(1, 'B', 100, 1500000));
    book.on_add_order(make_add(2, 'B', 200, 1499900));
    book.on_add_order(make_add(3, 'S', 300, 1500100));

    EXPECT_EQ(book.total_bid_shares(), 300u);
    EXPECT_EQ(book.total_ask_shares(), 300u);
}

// ---------------------------------------------------------------------------
// Test: Reset clears all state
// ---------------------------------------------------------------------------
TEST(BookBuilderTest, Reset) {
    BookBuilder book("AAPL");
    book.on_add_order(make_add(1, 'B', 100, 1500000));
    book.on_add_order(make_add(2, 'S', 100, 1500100));

    book.reset();

    EXPECT_EQ(book.order_count(), 0u);
    EXPECT_FALSE(book.has_two_sided_quote());
    EXPECT_EQ(book.best_bid(), 0);
    EXPECT_EQ(book.add_count(), 0u);
}

// ---------------------------------------------------------------------------
// Test: Large sequence of operations — book stays consistent
// ---------------------------------------------------------------------------
TEST(BookBuilderTest, LargeSequence) {
    BookBuilder book("TEST");

    // Add 10 orders: 5 bid levels below $150.00, 5 ask levels above $150.10
    // Bid prices: $149.50, $149.60, $149.70, $149.80, $149.90
    // Ask prices: $150.10, $150.20, $150.30, $150.40, $150.50
    uint32_t bid_prices[] = {1495000u, 1496000u, 1497000u, 1498000u, 1499000u};
    uint32_t ask_prices[] = {1501000u, 1502000u, 1503000u, 1504000u, 1505000u};

    uint64_t ref = 1;
    std::vector<uint64_t> bid_refs, ask_refs;

    for (int i = 0; i < 5; ++i) {
        uint64_t bid_ref = ref++;
        uint64_t ask_ref = ref++;
        bid_refs.push_back(bid_ref);
        ask_refs.push_back(ask_ref);
        book.on_add_order(make_add(bid_ref, 'B', 100, bid_prices[i], 1, bid_ref * 1000));
        book.on_add_order(make_add(ask_ref, 'S', 100, ask_prices[i], 1, ask_ref * 1000));
    }

    EXPECT_TRUE(book.has_two_sided_quote());
    EXPECT_EQ(book.bid_level_count(), 5u);
    EXPECT_EQ(book.ask_level_count(), 5u);
    EXPECT_LT(book.best_bid(), book.best_ask());

    // Delete all bid orders
    for (uint64_t r : bid_refs) {
        book.on_order_delete(make_delete(r));
    }

    EXPECT_EQ(book.bid_level_count(), 0u);
    EXPECT_FALSE(book.has_two_sided_quote());
}

// ---------------------------------------------------------------------------
// Test: Trade recording
// ---------------------------------------------------------------------------
TEST(BookBuilderTest, TradeRecording) {
    BookBuilder book("AAPL");
    book.on_add_order(make_add(1, 'B', 500, 1500000));
    book.on_add_order(make_add(2, 'S', 500, 1500100));

    book.on_order_executed(make_exec(1, 100, 1001));
    book.on_order_executed(make_exec(1, 200, 1002));

    EXPECT_EQ(book.trades().size(), 2u);
    EXPECT_EQ(book.trades()[0].match_number, 1001ULL);
    EXPECT_EQ(book.trades()[0].shares, 100u);
    EXPECT_EQ(book.trades()[1].match_number, 1002ULL);
    EXPECT_EQ(book.trades()[1].shares, 200u);
}

int main(int argc, char** argv) {
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}

// ---------------------------------------------------------------------------
// Test: Trade side is the aggressor, not the resting order
//
// An Order Executed message reports a fill of a *resting* order. When a
// resting bid is hit, the trade was sell-initiated; TradeRecord::side is
// documented as the aggressor side, so it must be 'S' (and 'B' when a
// resting offer is lifted).
// ---------------------------------------------------------------------------
TEST(BookBuilderTest, TradeSideIsAggressor) {
    BookBuilder book("AAPL");
    book.on_add_order(make_add(1, 'B', 500, 1500000));
    book.on_add_order(make_add(2, 'S', 500, 1500100));

    book.on_order_executed(make_exec(1, 100, 1001));   // seller hits the bid
    book.on_order_executed(make_exec(2, 100, 1002));   // buyer lifts the offer

    ASSERT_EQ(book.trades().size(), 2u);
    EXPECT_EQ(book.trades()[0].side, 'S');
    EXPECT_EQ(book.trades()[1].side, 'B');
    EXPECT_EQ(aggressor_side('B'), 'S');
    EXPECT_EQ(aggressor_side('S'), 'B');
}
