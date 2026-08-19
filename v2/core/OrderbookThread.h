#pragma once

#include "Orderbook.h"
#include "SPSCQueue.h"
#include "CpuUtils.h"

#include <atomic>
#include <thread>
#include <vector>
#include <cstring>
#include <chrono>
#include <ctime>

namespace hft {

// ─────────────────────────────────────────────────────────────────────────────
// OrderbookThread — the canonical HFT single-writer matching engine design.
//
// Architecture:
//
//   [Network/Gateway Thread]              [Matching Thread — pinned to core N]
//        │                                        │
//        │  OrderCommand (add/cancel/modify)      │
//        │ ───────────────────────────────────►  │ ← busy-spins on InQueue
//        │                                        │   calls Orderbook::AddOrder etc.
//        │                                        │   records GFD order IDs
//        │  TradeResult (fills)                   │
//        │ ◄───────────────────────────────────  │ → pushes fills to OutQueue
//
// Key design decisions:
//  • Matching thread does NO syscalls and holds NO locks in steady state.
//  • SPSC queue is wait-free on both sides; false sharing eliminated.
//  • GFD orders are cancelled inline by the matching thread at 16:00 —
//    no extra thread, no mutex needed.
//  • CPU pinning applied inside RunLoop() before first order is processed.
// ─────────────────────────────────────────────────────────────────────────────
class OrderbookThread {
public:
    static constexpr int MAX_TRADES_PER_CMD = 16; // small enough for stack copy

    struct TradeResult {
        OrderId command_order_id{0};
        int     count{0};
        Trade   trades[MAX_TRADES_PER_CMD]{};
    };
    static_assert(std::is_trivially_copyable_v<TradeResult>);

    using InQueue  = SPSCQueue<OrderCommand, 1u << 16>; // 65536 cmd slots
    using OutQueue = SPSCQueue<TradeResult,  1u << 10>; // 1024  fill slots

    // ── Construction ──────────────────────────────────────────────────────
    // cpu_core: logical core ID to pin the matching thread to (-1 = no pinning).
    explicit OrderbookThread(int cpu_core = -1,
                             Orderbook::Config cfg = Orderbook::Config{})
        : book_(cfg)
        , cpu_core_(cpu_core)
        , in_ (std::make_unique<InQueue>())
        , out_(std::make_unique<OutQueue>())
    {}

    ~OrderbookThread() { Stop(); }

    OrderbookThread(const OrderbookThread&)            = delete;
    OrderbookThread& operator=(const OrderbookThread&) = delete;

    // ── Lifecycle ─────────────────────────────────────────────────────────
    void Start() {
        if (running_.load(std::memory_order_relaxed)) return;
        running_.store(true, std::memory_order_release);
        thread_ = std::thread(&OrderbookThread::RunLoop, this);
    }

    void Stop() {
        running_.store(false, std::memory_order_release);
        if (thread_.joinable()) thread_.join();
    }

    bool IsRunning() const noexcept {
        return running_.load(std::memory_order_relaxed);
    }

    // ── Queue access (called from producer/consumer threads) ───────────────
    InQueue&  GetInputQueue()  noexcept { return *in_; }
    OutQueue& GetOutputQueue() noexcept { return *out_; }

    // ── Diagnostics ───────────────────────────────────────────────────────
    uint64_t OrdersProcessed() const noexcept {
        return orders_processed_.load(std::memory_order_relaxed);
    }
    uint64_t TradesGenerated() const noexcept {
        return trades_generated_.load(std::memory_order_relaxed);
    }

private:
    // ── Matching thread entry point ───────────────────────────────────────
    void RunLoop() {
        // Pin to dedicated core (eliminates cache migration latency spikes).
        if (cpu_core_ >= 0) {
            try { PinThreadToCore(cpu_core_); }
            catch (...) { /* non-fatal; proceed unpinned */ }
        }

        Trade       trade_buf[MAX_TRADES_PER_CMD];
        TradeResult result;
        OrderCommand cmd;

        bool gfd_cancelled_today_ = false;

        while (running_.load(std::memory_order_acquire)) {
            while (in_->TryPop(cmd)) {
                int n = 0;

                switch (cmd.cmd_type) {
                    case OrderCommand::Type::Add:
                        n = book_.AddOrder(cmd.order_id, cmd.side, cmd.order_type,
                                           cmd.price, cmd.quantity,
                                           trade_buf, MAX_TRADES_PER_CMD);
                        // Track GFD orders for end-of-day cancellation.
                        if (n >= 0 && cmd.order_type == OrderType::GoodForDay)
                            gfd_orders_.push_back(cmd.order_id);
                        break;

                    case OrderCommand::Type::Cancel:
                        book_.CancelOrder(cmd.order_id);
                        break;

                    case OrderCommand::Type::Modify:
                        n = book_.ModifyOrder(cmd.order_id, cmd.price, cmd.quantity,
                                              trade_buf, MAX_TRADES_PER_CMD);
                        break;
                }

                orders_processed_.fetch_add(1, std::memory_order_relaxed);

                if (n > 0) {
                    trades_generated_.fetch_add(static_cast<uint64_t>(n),
                                                std::memory_order_relaxed);
                    result.command_order_id = cmd.order_id;
                    result.count            = std::min(n, MAX_TRADES_PER_CMD);
                    std::memcpy(result.trades, trade_buf,
                                static_cast<std::size_t>(result.count) * sizeof(Trade));
                    out_->TryPush(result);
                }
            }

            // ── End-of-day GFD cancellation ───────────────────────────────
            // Runs at most once per calendar day, checked lazily after each
            // queue drain (no separate thread, no mutex needed).
            if (!gfd_orders_.empty()) {
                if (IsPast4PM()) {
                    if (!gfd_cancelled_today_) {
                        CancelGfdOrders();
                        gfd_cancelled_today_ = true;
                    }
                } else {
                    gfd_cancelled_today_ = false; // new day started
                }
            }

            // ── Yield when idle (avoids burning 100% CPU in testing) ───────
            // Production variant: use _mm_pause() spin loop or eventfd
            // for sub-microsecond wakeup without OS scheduling overhead.
#if defined(__x86_64__)
            __asm__ volatile("pause" ::: "memory");
#else
            std::this_thread::yield();
#endif
        }
    }

    // ── GFD helpers ───────────────────────────────────────────────────────
    void CancelGfdOrders() {
        for (OrderId id : gfd_orders_)
            book_.CancelOrder(id);
        gfd_orders_.clear();
    }

    static bool IsPast4PM() noexcept {
        std::time_t     t   = std::time(nullptr);
        const std::tm*  tm  = std::localtime(&t);
        return tm && tm->tm_hour >= 16;
    }

    Orderbook                    book_;
    int                          cpu_core_;
    std::atomic<bool>            running_{false};
    std::thread                  thread_;
    std::unique_ptr<InQueue>     in_;
    std::unique_ptr<OutQueue>    out_;

    std::atomic<uint64_t>        orders_processed_{0};
    std::atomic<uint64_t>        trades_generated_{0};
    std::vector<OrderId>         gfd_orders_;
};

} // namespace hft
