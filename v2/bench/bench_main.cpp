#include <benchmark/benchmark.h>
#include "Orderbook.h"
#include "CpuUtils.h"

#include <cstdint>
#include <random>
#include <vector>

using namespace hft;

// ── Shared state ──────────────────────────────────────────────────────────────
// Each benchmark creates its own Orderbook to avoid state bleed.
// Trade buffer is stack-allocated — zero heap in the measured region.

static constexpr int  TRADE_BUF_SIZE = 512;
static constexpr Price BASE_PRICE    = 10'000; // $100.00 in cents

// ─────────────────────────────────────────────────────────────────────────────
// BM_AddOrder_NoMatch
// Measures pure add latency when there is nothing to match against.
// This is the lower bound — it tells you the cost of pool alloc + level insert.
// ─────────────────────────────────────────────────────────────────────────────
static void BM_AddOrder_NoMatch(benchmark::State& state) {
    Orderbook ob(Orderbook::Config{100'000, 1u << 20, false});
    Trade     trades[TRADE_BUF_SIZE];
    OrderId   id = 1;

    for (auto _ : state) {
        // Alternate buy/sell at slightly different prices so they never cross.
        Side s = (id % 2 == 0) ? Side::Buy : Side::Sell;
        Price p = (s == Side::Buy) ? BASE_PRICE - 10 : BASE_PRICE + 10;

        int t = ob.AddOrder(id++, s, OrderType::GoodTillCancel,
                            p, 100, trades, TRADE_BUF_SIZE);
        benchmark::DoNotOptimize(t);

        // Reset every 500k orders to avoid pool exhaustion.
        if (id > 500'000) {
            state.PauseTiming();
            ob.Reset();
            id = 1;
            state.ResumeTiming();
        }
    }
}
BENCHMARK(BM_AddOrder_NoMatch)->Iterations(2'000'000)->Unit(benchmark::kNanosecond);

// ─────────────────────────────────────────────────────────────────────────────
// BM_AddOrder_AlwaysMatch
// Pre-loads N resting sells, then measures ONLY the matching buy add.
// ─────────────────────────────────────────────────────────────────────────────
static void BM_AddOrder_AlwaysMatch(benchmark::State& state) {
    static constexpr int PRELOAD = 400'000;
    Orderbook ob(Orderbook::Config{100'000, 1u << 20, false});
    Trade     trades[TRADE_BUF_SIZE];

    auto preload = [&]() {
        ob.Reset();
        for (int i = 1; i <= PRELOAD; ++i)
            ob.AddOrder(static_cast<OrderId>(i), Side::Sell,
                        OrderType::GoodTillCancel, BASE_PRICE, 100, trades, TRADE_BUF_SIZE);
    };
    preload();
    OrderId buy_id = PRELOAD + 1;

    for (auto _ : state) {
        int t = ob.AddOrder(buy_id++, Side::Buy, OrderType::GoodTillCancel,
                            BASE_PRICE, 100, trades, TRADE_BUF_SIZE);
        benchmark::DoNotOptimize(t);

        if (buy_id > PRELOAD * 2) {
            state.PauseTiming();
            preload();
            buy_id = PRELOAD + 1;
            state.ResumeTiming();
        }
    }
}
BENCHMARK(BM_AddOrder_AlwaysMatch)->Iterations(200'000)->Unit(benchmark::kNanosecond);


// ─────────────────────────────────────────────────────────────────────────────
// BM_CancelOrder
// Measures cancel latency: hash map lookup + intrusive list removal + pool free.
// ─────────────────────────────────────────────────────────────────────────────
static void BM_CancelOrder(benchmark::State& state) {
    const int N = 100'000;
    Orderbook ob(Orderbook::Config{100'000, 1u << 20, false});
    Trade     trades[TRADE_BUF_SIZE];

    // Pre-load N resting buy orders (no match — all at price 9000, asks at 11000).
    for (int i = 1; i <= N; ++i)
        ob.AddOrder(static_cast<OrderId>(i), Side::Buy,
                    OrderType::GoodTillCancel, 9000, 10, trades, TRADE_BUF_SIZE);

    int cancel_id = 1;
    for (auto _ : state) {
        if (cancel_id > N) {
            state.PauseTiming();
            ob.Reset();
            for (int i = 1; i <= N; ++i)
                ob.AddOrder(static_cast<OrderId>(i), Side::Buy,
                            OrderType::GoodTillCancel, 9000, 10, trades, TRADE_BUF_SIZE);
            cancel_id = 1;
            state.ResumeTiming();
        }
        bool ok = ob.CancelOrder(static_cast<OrderId>(cancel_id++));
        benchmark::DoNotOptimize(ok);
    }
}
BENCHMARK(BM_CancelOrder)->Iterations(500'000)->Unit(benchmark::kNanosecond);

// ─────────────────────────────────────────────────────────────────────────────
// BM_Throughput_Mixed
// Realistic mixed workload: 60% add, 30% cancel, 10% modify.
// Measures maximum sustained orders/second.
// ─────────────────────────────────────────────────────────────────────────────
static void BM_Throughput_Mixed(benchmark::State& state) {
    Orderbook ob(Orderbook::Config{100'000, 1u << 20, false});
    Trade     trades[TRADE_BUF_SIZE];

    std::mt19937 rng(42);
    std::uniform_int_distribution<Price>    price_dist(9990, 10010);
    std::uniform_int_distribution<Quantity> qty_dist(1, 100);

    std::vector<OrderId> live_ids;
    live_ids.reserve(100'000);
    OrderId next_id = 1;

    auto reload = [&]() {
        ob.Reset();
        live_ids.clear();
        next_id = 1;
    };

    int64_t ops = 0;
    for (auto _ : state) {
        int r = rng() % 10;
        if (r < 6 || live_ids.empty()) {
            // Add
            Price p = price_dist(rng);
            Side  s = (rng() % 2 == 0) ? Side::Buy : Side::Sell;
            ob.AddOrder(next_id, s, OrderType::GoodTillCancel,
                        p, qty_dist(rng), trades, TRADE_BUF_SIZE);
            if (ob.OrderCount() > ob.PoolFree() + ob.PoolUsed() - 10)
                reload(); // safety — don't exhaust pool
            else
                live_ids.push_back(next_id);
            ++next_id;
        } else if (r < 9 && !live_ids.empty()) {
            // Cancel
            std::size_t idx = rng() % live_ids.size();
            ob.CancelOrder(live_ids[idx]);
            live_ids[idx] = live_ids.back();
            live_ids.pop_back();
        } else {
            // Modify
            std::size_t idx = rng() % live_ids.size();
            Price new_p = price_dist(rng);
            ob.ModifyOrder(live_ids[idx], new_p, qty_dist(rng), trades, TRADE_BUF_SIZE);
        }
        ++ops;
        benchmark::DoNotOptimize(ops);

        if (next_id > 800'000) {
            state.PauseTiming();
            reload();
            state.ResumeTiming();
        }
    }

    state.SetItemsProcessed(state.iterations());
}
BENCHMARK(BM_Throughput_Mixed)->Iterations(1'000'000)->Unit(benchmark::kNanosecond);

// ─────────────────────────────────────────────────────────────────────────────
// BM_DeepBook_AddOrder
// Worst-case for UpdateBestBid/Ask scan: 1000 resting levels, then add+match.
// Shows that the O(spread) scan stays fast even with a deep book.
// ─────────────────────────────────────────────────────────────────────────────
static void BM_DeepBook_Match(benchmark::State& state) {
    Orderbook ob(Orderbook::Config{100'000, 1u << 20, false});
    Trade     trades[TRADE_BUF_SIZE];

    // Pre-populate 1000 bid levels (9000–9999) and 1000 ask levels (10001–11000).
    OrderId id = 1;
    for (Price p = 9000; p <= 9999; ++p)
        ob.AddOrder(id++, Side::Buy, OrderType::GoodTillCancel, p, 10, trades, TRADE_BUF_SIZE);
    for (Price p = 10001; p <= 11000; ++p)
        ob.AddOrder(id++, Side::Sell, OrderType::GoodTillCancel, p, 10, trades, TRADE_BUF_SIZE);

    for (auto _ : state) {
        // Aggressive sell at 9999 — crosses best bid.
        ob.AddOrder(id++, Side::Sell, OrderType::GoodTillCancel, 9999, 5, trades, TRADE_BUF_SIZE);
        // Refill immediately to keep book deep.
        ob.AddOrder(id++, Side::Buy,  OrderType::GoodTillCancel, 9999, 5, trades, TRADE_BUF_SIZE);
        benchmark::DoNotOptimize(id);

        if (id > 900'000) {
            state.PauseTiming();
            ob.Reset();
            id = 1;
            for (Price p = 9000; p <= 9999; ++p)
                ob.AddOrder(id++, Side::Buy, OrderType::GoodTillCancel, p, 10, trades, TRADE_BUF_SIZE);
            for (Price p = 10001; p <= 11000; ++p)
                ob.AddOrder(id++, Side::Sell, OrderType::GoodTillCancel, p, 10, trades, TRADE_BUF_SIZE);
            state.ResumeTiming();
        }
    }
}
BENCHMARK(BM_DeepBook_Match)->Iterations(200'000)->Unit(benchmark::kNanosecond);

// ─────────────────────────────────────────────────────────────────────────────
// BM_LatencyPercentiles
// Uses RDTSC + LatencyHistogram to report p50/p99/p999.
// This is the number HFT interviewers actually ask about.
// Run after CPU is warm — first call calibrates TSC frequency.
// ─────────────────────────────────────────────────────────────────────────────
static void BM_LatencyPercentiles_AddMatch(benchmark::State& state) {
    // Calibrate TSC → ns conversion (10ms sleep, stable on invariant-TSC CPUs).
    const double ns_per_tick = CalibrateNsPerTick(10'000'000);

    static constexpr int PRELOAD = 300'000;
    Orderbook ob(Orderbook::Config{100'000, 1u << 20});
    Trade     trades[TRADE_BUF_SIZE];
    LatencyHistogram hist;

    auto preload = [&]() {
        ob.Reset();
        hist.Reset();
        for (int i = 1; i <= PRELOAD; ++i)
            ob.AddOrder(static_cast<OrderId>(i), Side::Sell,
                        OrderType::GoodTillCancel, BASE_PRICE, 100, trades, TRADE_BUF_SIZE);
    };
    preload();
    OrderId buy_id = PRELOAD + 1;

    for (auto _ : state) {
        const uint64_t t0 = Rdtscp();
        int t = ob.AddOrder(buy_id++, Side::Buy, OrderType::GoodTillCancel,
                            BASE_PRICE, 100, trades, TRADE_BUF_SIZE);
        const uint64_t t1 = Rdtscp();
        benchmark::DoNotOptimize(t);

        hist.Record(TscDeltaToNs(t1 - t0, ns_per_tick));

        if (buy_id > PRELOAD * 2) {
            state.PauseTiming();
            preload();
            buy_id = PRELOAD + 1;
            state.ResumeTiming();
        }
    }

    // Publish percentiles as benchmark counters.
    state.counters["p50_ns"]  = benchmark::Counter(hist.Percentile(50.0));
    state.counters["p99_ns"]  = benchmark::Counter(hist.Percentile(99.0));
    state.counters["p999_ns"] = benchmark::Counter(hist.Percentile(99.9));
    state.counters["mean_ns"] = benchmark::Counter(hist.Mean());
    state.counters["max_ns"]  = benchmark::Counter(static_cast<double>(hist.Max()));
}
BENCHMARK(BM_LatencyPercentiles_AddMatch)->Iterations(200'000)->Unit(benchmark::kNanosecond);

static void BM_LatencyPercentiles_Cancel(benchmark::State& state) {
    const double ns_per_tick = CalibrateNsPerTick(10'000'000);

    static constexpr int N = 200'000;
    Orderbook ob(Orderbook::Config{100'000, 1u << 20});
    Trade     trades[TRADE_BUF_SIZE];
    LatencyHistogram hist;

    auto preload = [&]() {
        ob.Reset();
        hist.Reset();
        for (int i = 1; i <= N; ++i)
            ob.AddOrder(static_cast<OrderId>(i), Side::Buy,
                        OrderType::GoodTillCancel, 9000, 10, trades, TRADE_BUF_SIZE);
    };
    preload();
    int cancel_id = 1;

    for (auto _ : state) {
        if (cancel_id > N) {
            state.PauseTiming();
            preload();
            cancel_id = 1;
            state.ResumeTiming();
        }

        const uint64_t t0 = Rdtscp();
        bool ok = ob.CancelOrder(static_cast<OrderId>(cancel_id++));
        const uint64_t t1 = Rdtscp();
        benchmark::DoNotOptimize(ok);

        hist.Record(TscDeltaToNs(t1 - t0, ns_per_tick));
    }

    state.counters["p50_ns"]  = benchmark::Counter(hist.Percentile(50.0));
    state.counters["p99_ns"]  = benchmark::Counter(hist.Percentile(99.0));
    state.counters["p999_ns"] = benchmark::Counter(hist.Percentile(99.9));
    state.counters["mean_ns"] = benchmark::Counter(hist.Mean());
    state.counters["max_ns"]  = benchmark::Counter(static_cast<double>(hist.Max()));
}
BENCHMARK(BM_LatencyPercentiles_Cancel)->Iterations(200'000)->Unit(benchmark::kNanosecond);

BENCHMARK_MAIN();
