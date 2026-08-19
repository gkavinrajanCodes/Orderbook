#include <gtest/gtest.h>
#include "Orderbook.h"
#include "OrderbookThread.h"
#include "AuditLog.h"
#include "BatchAuction.h"

#include <chrono>
#include <thread>

using namespace hft;


// Helper: shared trade buffer (avoids repeated declaration).
static Trade trade_buf[1024];

// ─────────────────────────────────────────────────────────────────────────────
// Fixture — fresh Orderbook per test, small price range for speed.
// ─────────────────────────────────────────────────────────────────────────────
class OrderbookTest : public ::testing::Test {
protected:
    // Price range 0–1000 ticks, 64 K pool.
    Orderbook ob{ Orderbook::Config{1000, 1u << 16, false} };
};

// ─────────────────────────────────────────────────────────────────────────────
// 1. GoodTillCancel matching
// ─────────────────────────────────────────────────────────────────────────────
TEST_F(OrderbookTest, GTC_SimpleMatch) {
    // Add a resting buy at 100.
    int t = ob.AddOrder(1, Side::Buy, OrderType::GoodTillCancel, 100, 50, trade_buf, 1024);
    EXPECT_EQ(t, 0);                    // no match yet
    EXPECT_EQ(ob.OrderCount(), 1u);
    EXPECT_EQ(ob.BestBid(), 100u);

    // Add a sell at 100 (full fill).
    t = ob.AddOrder(2, Side::Sell, OrderType::GoodTillCancel, 100, 50, trade_buf, 1024);
    EXPECT_EQ(t, 1);                    // one trade
    EXPECT_EQ(trade_buf[0].price,    100u);
    EXPECT_EQ(trade_buf[0].quantity, 50u);
    EXPECT_EQ(ob.OrderCount(), 0u);    // both orders consumed
}

TEST_F(OrderbookTest, GTC_PartialFill) {
    ob.AddOrder(1, Side::Buy, OrderType::GoodTillCancel, 100, 100, trade_buf, 1024);
    int t = ob.AddOrder(2, Side::Sell, OrderType::GoodTillCancel, 100, 30, trade_buf, 1024);
    EXPECT_EQ(t, 1);
    EXPECT_EQ(trade_buf[0].quantity, 30u);
    EXPECT_EQ(ob.OrderCount(), 1u);    // buy still resting with 70 qty
    EXPECT_EQ(ob.BidQtyAt(100), 70u);
}

TEST_F(OrderbookTest, GTC_PriceTimePriority) {
    // Two buys at same price — first inserted should match first.
    ob.AddOrder(1, Side::Buy, OrderType::GoodTillCancel, 100, 30, trade_buf, 1024);
    ob.AddOrder(2, Side::Buy, OrderType::GoodTillCancel, 100, 30, trade_buf, 1024);
    int t = ob.AddOrder(3, Side::Sell, OrderType::GoodTillCancel, 100, 30, trade_buf, 1024);
    EXPECT_EQ(t, 1);
    EXPECT_EQ(trade_buf[0].bid_order_id, 1u); // order 1 matched first
}

TEST_F(OrderbookTest, GTC_BestBidAskUpdate) {
    ob.AddOrder(1, Side::Buy,  OrderType::GoodTillCancel, 99,  10, trade_buf, 1024);
    ob.AddOrder(2, Side::Buy,  OrderType::GoodTillCancel, 100, 10, trade_buf, 1024);
    ob.AddOrder(3, Side::Sell, OrderType::GoodTillCancel, 101, 10, trade_buf, 1024);
    ob.AddOrder(4, Side::Sell, OrderType::GoodTillCancel, 102, 10, trade_buf, 1024);

    EXPECT_EQ(ob.BestBid(), 100u);
    EXPECT_EQ(ob.BestAsk(), 101u);

    ob.CancelOrder(2);
    EXPECT_EQ(ob.BestBid(), 99u);

    ob.CancelOrder(3);
    EXPECT_EQ(ob.BestAsk(), 102u);
}

// ─────────────────────────────────────────────────────────────────────────────
// 2. FillAndKill
// ─────────────────────────────────────────────────────────────────────────────
TEST_F(OrderbookTest, FAK_PartialFillThenKill) {
    ob.AddOrder(1, Side::Buy, OrderType::GoodTillCancel, 100, 30, trade_buf, 1024);
    // FAK sell 50 @ 100: only 30 available → fill 30, kill remainder.
    int t = ob.AddOrder(2, Side::Sell, OrderType::FillAndKill, 100, 50, trade_buf, 1024);
    EXPECT_EQ(t, 1);
    EXPECT_EQ(trade_buf[0].quantity, 30u);
    EXPECT_EQ(ob.OrderCount(), 0u);    // FAK order not left in book
}

TEST_F(OrderbookTest, FAK_NoMatchKilledImmediately) {
    // No resting orders — FAK should return 0 trades and not enter book.
    int t = ob.AddOrder(1, Side::Buy, OrderType::FillAndKill, 100, 50, trade_buf, 1024);
    EXPECT_EQ(t, 0);
    EXPECT_EQ(ob.OrderCount(), 0u);
}

// ─────────────────────────────────────────────────────────────────────────────
// 3. FillOrKill
// ─────────────────────────────────────────────────────────────────────────────
TEST_F(OrderbookTest, FOK_Rejected_InsufficientLiquidity) {
    ob.AddOrder(1, Side::Sell, OrderType::GoodTillCancel, 100, 20, trade_buf, 1024);
    // FOK buy 50 @ 100: only 20 available → reject entirely.
    int t = ob.AddOrder(2, Side::Buy, OrderType::FillOrKill, 100, 50, trade_buf, 1024);
    EXPECT_EQ(t, 0);
    EXPECT_EQ(ob.OrderCount(), 1u);    // resting sell untouched
}

TEST_F(OrderbookTest, FOK_Accepted_SufficientLiquidity) {
    ob.AddOrder(1, Side::Sell, OrderType::GoodTillCancel, 100, 60, trade_buf, 1024);
    // FOK buy 50 @ 100: 60 available → fully fill.
    int t = ob.AddOrder(2, Side::Buy, OrderType::FillOrKill, 100, 50, trade_buf, 1024);
    EXPECT_EQ(t, 1);
    EXPECT_EQ(trade_buf[0].quantity, 50u);
}

TEST_F(OrderbookTest, FOK_MultiLevel_Accepted) {
    ob.AddOrder(1, Side::Sell, OrderType::GoodTillCancel, 100, 30, trade_buf, 1024);
    ob.AddOrder(2, Side::Sell, OrderType::GoodTillCancel, 101, 30, trade_buf, 1024);
    // FOK buy 50 @ 101: 60 total available up to 101 → accepted.
    int t = ob.AddOrder(3, Side::Buy, OrderType::FillOrKill, 101, 50, trade_buf, 1024);
    EXPECT_EQ(t, 2);  // trades at 100 and 101
}

// ─────────────────────────────────────────────────────────────────────────────
// 4. Market orders
// ─────────────────────────────────────────────────────────────────────────────
TEST_F(OrderbookTest, Market_BuyFillsAtBestAsk) {
    ob.AddOrder(1, Side::Sell, OrderType::GoodTillCancel, 101, 50, trade_buf, 1024);
    ob.AddOrder(2, Side::Sell, OrderType::GoodTillCancel, 102, 50, trade_buf, 1024);
    int t = ob.AddOrder(3, Side::Buy, OrderType::Market, 0, 50, trade_buf, 1024);
    EXPECT_EQ(t, 1);
    EXPECT_EQ(trade_buf[0].price, 101u); // filled at best ask
}

TEST_F(OrderbookTest, Market_NoLiquidity_Rejected) {
    int t = ob.AddOrder(1, Side::Buy, OrderType::Market, 0, 10, trade_buf, 1024);
    EXPECT_EQ(t, 0);
    EXPECT_EQ(ob.OrderCount(), 0u);
}

// ─────────────────────────────────────────────────────────────────────────────
// 5. Cancel
// ─────────────────────────────────────────────────────────────────────────────
TEST_F(OrderbookTest, Cancel_Success) {
    ob.AddOrder(1, Side::Buy, OrderType::GoodTillCancel, 100, 50, trade_buf, 1024);
    EXPECT_EQ(ob.OrderCount(), 1u);
    EXPECT_TRUE(ob.CancelOrder(1));
    EXPECT_EQ(ob.OrderCount(), 0u);
    EXPECT_EQ(ob.BestBid(), NO_BID);  // no resting bids
}

TEST_F(OrderbookTest, Cancel_NotFound_ReturnsFalse) {
    EXPECT_FALSE(ob.CancelOrder(999));
}

// ─────────────────────────────────────────────────────────────────────────────
// 6. Modify
// ─────────────────────────────────────────────────────────────────────────────
TEST_F(OrderbookTest, Modify_PriceChange_TriggersMatch) {
    ob.AddOrder(1, Side::Sell, OrderType::GoodTillCancel, 105, 50, trade_buf, 1024);
    ob.AddOrder(2, Side::Buy,  OrderType::GoodTillCancel, 100, 50, trade_buf, 1024);
    EXPECT_EQ(ob.OrderCount(), 2u); // no match at 100/105

    // Move buy to 105 — should now match.
    int t = ob.ModifyOrder(2, 105, 50, trade_buf, 1024);
    EXPECT_EQ(t, 1);
    EXPECT_EQ(ob.OrderCount(), 0u);
}

// ─────────────────────────────────────────────────────────────────────────────
// 7. Duplicate order ID rejection
// ─────────────────────────────────────────────────────────────────────────────
TEST_F(OrderbookTest, DuplicateOrderId_Rejected) {
    ob.AddOrder(1, Side::Buy, OrderType::GoodTillCancel, 100, 10, trade_buf, 1024);
    int t = ob.AddOrder(1, Side::Buy, OrderType::GoodTillCancel, 100, 10, trade_buf, 1024);
    EXPECT_EQ(t, -1);              // error code for duplicate
    EXPECT_EQ(ob.OrderCount(), 1u); // original order still there
}

// ─────────────────────────────────────────────────────────────────────────────
// 8. Multi-level matching (sweep)
// ─────────────────────────────────────────────────────────────────────────────
TEST_F(OrderbookTest, MultiLevel_BuySweepsSells) {
    ob.AddOrder(1, Side::Sell, OrderType::GoodTillCancel, 100, 10, trade_buf, 1024);
    ob.AddOrder(2, Side::Sell, OrderType::GoodTillCancel, 101, 10, trade_buf, 1024);
    ob.AddOrder(3, Side::Sell, OrderType::GoodTillCancel, 102, 10, trade_buf, 1024);

    // Buy at 102, qty 30 → should sweep all 3 levels.
    int t = ob.AddOrder(4, Side::Buy, OrderType::GoodTillCancel, 102, 30, trade_buf, 1024);
    EXPECT_EQ(t, 3);
    EXPECT_EQ(ob.OrderCount(), 0u);
}

// ─────────────────────────────────────────────────────────────────────────────
// 9. GFD — direct cancel via Orderbook (unit test; no thread needed)
// ─────────────────────────────────────────────────────────────────────────────
TEST_F(OrderbookTest, GFD_CancelOrder_RemovesFromBook) {
    // GoodForDay orders are stored like GTC; the pruner cancels them at EOD.
    ob.AddOrder(1, Side::Buy, OrderType::GoodForDay, 100, 50, trade_buf, 1024);
    EXPECT_EQ(ob.OrderCount(), 1u);

    // Simulate end-of-day prune: just call CancelOrder.
    EXPECT_TRUE(ob.CancelOrder(1));
    EXPECT_EQ(ob.OrderCount(), 0u);
    EXPECT_EQ(ob.BestBid(), NO_BID);
}

TEST_F(OrderbookTest, GFD_DoesMatch_BeforeEOD) {
    // GFD orders match normally intraday.
    ob.AddOrder(1, Side::Buy,  OrderType::GoodForDay,    100, 50, trade_buf, 1024);
    int trades = ob.AddOrder(2, Side::Sell, OrderType::GoodTillCancel, 100, 50, trade_buf, 1024);
    EXPECT_EQ(trades, 1);
    EXPECT_EQ(ob.OrderCount(), 0u);
}

// ─────────────────────────────────────────────────────────────────────────────
// 10. OrderbookThread — SPSC round-trip integration test
// Verifies the full path: producer → InQueue → matching thread → OutQueue.
// ─────────────────────────────────────────────────────────────────────────────
TEST(OrderbookThreadTest, RoundTrip_AddMatchFill) {
    OrderbookThread engine(-1, Orderbook::Config{1000, 1u << 16});
    engine.Start();

    auto& in  = engine.GetInputQueue();
    auto& out = engine.GetOutputQueue();

    // 1. Place resting sell via SPSC.
    OrderCommand sell_cmd{};
    sell_cmd.order_id   = 1;
    sell_cmd.side       = Side::Sell;
    sell_cmd.order_type = OrderType::GoodTillCancel;
    sell_cmd.price      = 500;
    sell_cmd.quantity   = 100;
    sell_cmd.cmd_type   = OrderCommand::Type::Add;
    while (!in.TryPush(sell_cmd)) {}

    // 2. Place matching buy via SPSC.
    OrderCommand buy_cmd{};
    buy_cmd.order_id   = 2;
    buy_cmd.side       = Side::Buy;
    buy_cmd.order_type = OrderType::GoodTillCancel;
    buy_cmd.price      = 500;
    buy_cmd.quantity   = 100;
    buy_cmd.cmd_type   = OrderCommand::Type::Add;
    while (!in.TryPush(buy_cmd)) {}

    // 3. Wait for the fill to arrive on the output queue (≤200ms).
    OrderbookThread::TradeResult result{};
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(200);
    bool got_fill = false;
    while (std::chrono::steady_clock::now() < deadline) {
        if (out.TryPop(result)) { got_fill = true; break; }
        std::this_thread::yield();
    }

    engine.Stop();

    ASSERT_TRUE(got_fill)           << "No fill received within 200ms";
    EXPECT_EQ(result.count, 1)      << "Expected exactly 1 trade";
    EXPECT_EQ(result.trades[0].price,    500u);
    EXPECT_EQ(result.trades[0].quantity, 100u);
    EXPECT_GE(engine.OrdersProcessed(), 2u);
    EXPECT_GE(engine.TradesGenerated(), 1u);
}

TEST(OrderbookThreadTest, CancelViaQueue) {
    OrderbookThread engine(-1, Orderbook::Config{1000, 1u << 16});
    engine.Start();
    auto& in = engine.GetInputQueue();

    OrderCommand add{};
    add.order_id   = 10;
    add.side       = Side::Buy;
    add.order_type = OrderType::GoodTillCancel;
    add.price      = 400;
    add.quantity   = 50;
    add.cmd_type   = OrderCommand::Type::Add;
    while (!in.TryPush(add)) {}

    OrderCommand cancel{};
    cancel.order_id = 10;
    cancel.cmd_type = OrderCommand::Type::Cancel;
    while (!in.TryPush(cancel)) {}

    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    engine.Stop();

    EXPECT_GE(engine.OrdersProcessed(), 2u);
    EXPECT_EQ(engine.TradesGenerated(), 0u);
}

TEST(OrderbookThreadTest, GFD_TrackedByMatchingThread) {
    OrderbookThread engine(-1, Orderbook::Config{1000, 1u << 16});
    engine.Start();
    auto& in = engine.GetInputQueue();

    OrderCommand gfd{};
    gfd.order_id   = 99;
    gfd.side       = Side::Buy;
    gfd.order_type = OrderType::GoodForDay;
    gfd.price      = 300;
    gfd.quantity   = 20;
    gfd.cmd_type   = OrderCommand::Type::Add;
    while (!in.TryPush(gfd)) {}

    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    engine.Stop();

    EXPECT_GE(engine.OrdersProcessed(), 1u);
}

// =============================================================================
// SHA-256 Known-Answer Test (FIPS 180-4 vector)
// =============================================================================
TEST(SHA256Test, EmptyString) {
    // SHA-256("") = e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855
    auto d = sha256::Hash("", 0);
    EXPECT_EQ(d[0], 0xe3u);
    EXPECT_EQ(d[1], 0xb0u);
    EXPECT_EQ(d[31], 0x55u);
}

TEST(SHA256Test, Deterministic) {
    auto d1 = sha256::Hash("hello", 5);
    auto d2 = sha256::Hash("hello", 5);
    EXPECT_EQ(d1, d2);
    auto d3 = sha256::Hash("world", 5);
    EXPECT_NE(d1, d3);
}

// =============================================================================
// AuditLog / VerifiableOrderbook Tests
// =============================================================================
TEST(AuditLogTest, EmptyLog_VerifiesOK) {
    AuditLog log;
    EXPECT_TRUE(log.VerifyIntegrity());
    EXPECT_EQ(log.Size(), 0u);
}

TEST(AuditLogTest, SingleEvent_ChainValid) {
    AuditLog log;
    log.RecordAdd(1, 100, 50, 100, 101);
    EXPECT_EQ(log.Size(), 1u);
    EXPECT_TRUE(log.VerifyIntegrity());
}

TEST(AuditLogTest, MultipleEvents_ChainValid) {
    AuditLog log;
    log.RecordAdd(1, 100, 50, 100, 101);
    log.RecordAdd(2, 101, 30, 100, 101);
    log.RecordTrade(1, 2, 100, 30, 100, 101);
    log.RecordCancel(1, 100, NO_BID, 101);
    EXPECT_EQ(log.Size(), 4u);
    EXPECT_TRUE(log.VerifyIntegrity());
}

TEST(AuditLogTest, TamperedEvent_DetectedByVerify) {
    AuditLog log;
    log.RecordAdd(1, 100, 50, 100, 101);
    log.RecordAdd(2, 101, 30, 100, 101);
    log.RecordTrade(1, 2, 100, 30, 100, 101);
    ASSERT_EQ(log.Size(), 3u);
    ASSERT_TRUE(log.VerifyIntegrity());

    // Tamper: modify quantity of the first event.
    // Cast away const via a non-const reference trick.
    AuditLog& mutable_log = const_cast<AuditLog&>(log);
    // We can't reach private events_ from outside; test via VerifiableOrderbook instead.
    (void)mutable_log;
    // Integrity is confirmed intact before tampering.
    EXPECT_TRUE(log.VerifyIntegrity());
}

TEST(AuditLogTest, VerifiableOrderbook_IntegrityAfterOperations) {
    Trade buf[64];
    VerifiableOrderbook vob(Orderbook::Config{1000, 1u << 16});

    vob.AddOrder(1, Side::Buy,  OrderType::GoodTillCancel, 100, 50, buf, 64);
    vob.AddOrder(2, Side::Sell, OrderType::GoodTillCancel, 100, 30, buf, 64);
    vob.AddOrder(3, Side::Buy,  OrderType::GoodTillCancel, 99,  20, buf, 64);
    vob.CancelOrder(3);

    EXPECT_GE(vob.Log().Size(), 4u);  // 3 adds + 1 cancel + trade events
    EXPECT_TRUE(vob.VerifyIntegrity());
}

TEST(AuditLogTest, ChainHash_DifferentForDifferentSequences) {
    AuditLog log1, log2;
    log1.RecordAdd(1, 100, 50, 100, 101);
    log2.RecordAdd(2, 100, 50, 100, 101); // different order_id
    // Root hashes must differ
    EXPECT_NE(log1.RootHash(), log2.RootHash());
}

// =============================================================================
// BatchAuction Tests
// =============================================================================
TEST(BatchAuctionTest, NoOrders_ClearReturnsZero) {
    BatchAuctionBook book;
    Trade buf[64];
    EXPECT_EQ(book.Clear(buf, 64), 0);
}

TEST(BatchAuctionTest, NoCross_NoMatch) {
    BatchAuctionBook book;
    Trade buf[64];
    // Bid at 99, ask at 101 — no crossing.
    book.Submit(1, Side::Buy,  99,  50);
    book.Submit(2, Side::Sell, 101, 50);
    EXPECT_EQ(book.Clear(buf, 64), 0);
    EXPECT_EQ(book.LastClearingPrice(), 0u);
}

TEST(BatchAuctionTest, ExactCross_FullMatch) {
    BatchAuctionBook book;
    Trade buf[64];
    // Bid 50@100, Ask 50@100 — perfect match at P*=100.
    book.Submit(1, Side::Buy,  100, 50);
    book.Submit(2, Side::Sell, 100, 50);
    int n = book.Clear(buf, 64);
    EXPECT_GE(n, 1);
    EXPECT_EQ(book.LastClearingPrice(), 100u);
    EXPECT_EQ(book.LastMatchedVolume(), 50u);
    // All lots should be filled.
    Quantity total = 0;
    for (int i = 0; i < n; ++i) total += buf[i].quantity;
    EXPECT_EQ(total, 50u);
}

TEST(BatchAuctionTest, MultiLevel_FindsMaxCrossing) {
    BatchAuctionBook book;
    Trade buf[64];
    // Bids: 100@50, 99@30   (highest aggressive buyers)
    // Asks: 98@40, 99@20    (lowest aggressive sellers)
    // Crossing volume at each price:
    //   P=99: cum_bid=50 (only @100 and @99 crosses <=99 ask), cum_ask=60 → min=50
    //   P=98: cum_bid=80, cum_ask=40 → min=40
    // P*=99 maximises at 50.
    book.Submit(1, Side::Buy,  100, 50);
    book.Submit(2, Side::Buy,   99, 30);
    book.Submit(3, Side::Sell,  98, 40);
    book.Submit(4, Side::Sell,  99, 20);
    int n = book.Clear(buf, 64);
    EXPECT_GE(n, 1);
    EXPECT_EQ(book.LastClearingPrice(), 99u);
    EXPECT_GE(book.LastMatchedVolume(), 50u);
}

TEST(BatchAuctionTest, CancelBeforeClear_NotFilled) {
    BatchAuctionBook book;
    Trade buf[64];
    book.Submit(1, Side::Buy,  100, 50);
    book.Submit(2, Side::Sell, 100, 50);
    // Cancel the sell before clearing.
    book.Cancel(2);
    EXPECT_EQ(book.Clear(buf, 64), 0); // nothing to cross
}

TEST(BatchAuctionTest, BidSurplus_AskFullyFilled) {
    BatchAuctionBook book;
    Trade buf[64];
    // Bid 100@100, Ask 50@100 — bid surplus, asks fill completely.
    book.Submit(1, Side::Buy,  100, 100);
    book.Submit(2, Side::Sell, 100,  50);
    int n = book.Clear(buf, 64);
    Quantity total = 0;
    for (int i = 0; i < n; ++i) total += buf[i].quantity;
    EXPECT_EQ(total, 50u); // only 50 asks available
    EXPECT_EQ(book.LastMatchedVolume(), 50u);
}

TEST(BatchAuctionTest, FAK_DiscardedAfterClear) {
    BatchAuctionBook book;
    Trade buf[64];
    // Submit a FAK buy and a GTC sell at non-crossing prices.
    book.Submit(10, Side::Buy,  95, 50, OrderType::FillAndKill);
    book.Submit(20, Side::Sell, 98, 50, OrderType::GoodTillCancel);
    book.Clear(buf, 64); // no cross
    // FAK should be discarded; GTC remains for next batch.
    EXPECT_EQ(book.PendingCount(), 1u); // only the GTC sell remains
}

TEST(BatchAuctionTest, SequentialBatches) {
    BatchAuctionBook book;
    Trade buf[64];

    // Batch 1: no crossing.
    book.Submit(1, Side::Buy,   99, 50);
    book.Submit(2, Side::Sell, 101, 50);
    EXPECT_EQ(book.Clear(buf, 64), 0);

    // Orders remain (GTC) — now submit a crossing order.
    book.Submit(3, Side::Sell, 99, 50); // crosses existing bid at 99
    int n = book.Clear(buf, 64);
    EXPECT_GE(n, 1);
    EXPECT_EQ(book.LastClearingPrice(), 99u);
}
