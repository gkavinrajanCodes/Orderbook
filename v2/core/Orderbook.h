#pragma once

#include "Types.h"
#include "Order.h"
#include "PriceLevel.h"
#include "OrderPool.h"
#include "FlatHashMap.h"
#include "PriceBitmap.h"

#include <memory>
#include <cstddef>

namespace hft {

// ─────────────────────────────────────────────────────────────────────────────
// Orderbook — array-indexed, lock-free-on-hot-path matching engine.
//
// Performance model vs V1:
//
//  V1                              V2
//  ─────────────────────────────── ──────────────────────────────────────────
//  std::map  → O(log n) + alloc    Price array → O(1) direct index, no alloc
//  shared_ptr per order            Slab pool   → zero malloc in hot path
//  std::list node per order        Intrusive   → order IS the list node
//  Global mutex                    No mutex    → single-threaded-per-book
//  std::vector<Trade> return       Caller buf  → zero allocation on match
//
// Threading model:
//  One Orderbook instance per trading instrument.
//  One dedicated OS thread per orderbook, pinned to a CPU core.
//  Inter-thread communication uses the SPSCQueue<OrderCommand>.
//  Inside the matching thread there are ZERO locks.
//
// Price range:
//  Heap-allocated arrays of size (max_price + 1) PriceLevels.
//  Default: 1 000 001 levels @ 64 bytes each = ~64 MB per side (128 MB total).
//  Configurable at construction; memory is paid once at startup.
// ─────────────────────────────────────────────────────────────────────────────
class Orderbook {
public:
    // ── Configuration ─────────────────────────────────────────────────────
    struct Config {
        Price       max_price   = 1'000'000;
        std::size_t pool_size   = 1u << 20;
        bool        huge_pages  = false;

        Config() = default;
        Config(Price mp, std::size_t ps, bool hp = false)
            : max_price(mp), pool_size(ps), huge_pages(hp) {}
    };

    explicit Orderbook(Config cfg);  // use Config{} explicitly for defaults
    static  Config DefaultConfig()   { return Config{}; }

    // Non-copyable, non-movable (raw pointers into owned arrays).
    Orderbook(const Orderbook&)            = delete;
    Orderbook& operator=(const Orderbook&) = delete;
    Orderbook(Orderbook&&)                 = delete;
    Orderbook& operator=(Orderbook&&)      = delete;

    ~Orderbook() = default;

    // ── Core operations ───────────────────────────────────────────────────
    //
    // All three methods write generated trades into the caller-supplied buffer
    // (no heap allocation for the result).  Returns the number of trades filled,
    // or -1 on hard error (pool exhausted, invalid price, duplicate ID).

    int  AddOrder(OrderId id, Side side, OrderType type,
                  Price price, Quantity qty,
                  Trade* trade_buf, int buf_size) noexcept;

    bool CancelOrder(OrderId id) noexcept;

    int  ModifyOrder(OrderId id, Price new_price, Quantity new_qty,
                     Trade* trade_buf, int buf_size) noexcept;

    // Reset book to empty state (keeps allocated memory, re-zeroes levels).
    // Used for benchmark warm-restart without re-allocating pool/arrays.
    void Reset() noexcept;

    // ── Top-of-book queries (O(1)) ────────────────────────────────────────
    Price    BestBid()         const noexcept { return best_bid_; }
    Price    BestAsk()         const noexcept { return best_ask_; }
    bool     HasBids()         const noexcept { return best_bid_ != NO_BID; }
    bool     HasAsks()         const noexcept { return best_ask_ != INVALID_PRICE; }
    Quantity BidQtyAt(Price p) const noexcept;
    Quantity AskQtyAt(Price p) const noexcept;

    // ── Book-depth queries ────────────────────────────────────────────────
    std::size_t OrderCount()   const noexcept;
    std::size_t BidLevels()    const noexcept;
    std::size_t AskLevels()    const noexcept;

    // ── Pool diagnostics ──────────────────────────────────────────────────
    std::size_t PoolUsed()     const noexcept { return pool_.UsedCount(); }
    std::size_t PoolFree()     const noexcept { return pool_.FreeCount(); }

private:
    // ── Configuration ─────────────────────────────────────────────────────
    Price  max_price_;
    bool   huge_pages_;

    // ── Top-of-book cache (O(1) access) ───────────────────────────────────
    Price  best_bid_{NO_BID};          // highest resting bid price (0 = none)
    Price  best_ask_{INVALID_PRICE};   // lowest  resting ask price (max = none)

    // ── Price level arrays ────────────────────────────────────────────────
    std::unique_ptr<PriceLevel[]> bids_;
    std::unique_ptr<PriceLevel[]> asks_;

    // ── Order slab allocator ───────────────────────────────────────────────
    // Declared before bid_map_/ask_map_ to match constructor init order.
    OrderPool pool_;

    // ── O(1) best-price bitmaps ───────────────────────────────────────────
    PriceBitmap bid_map_;
    PriceBitmap ask_map_;

    // ── Order lookup: OrderId → Order* ────────────────────────────────────
    // FlatHashMap: open-addressing, backshift deletion, no heap in hot path.
    // Capacity = pool_size (can't have more live orders than pool slots).
    FlatHashMap order_map_;

    // ── Internal helpers ──────────────────────────────────────────────────
    int  MatchOrders(Trade* buf, int buf_size) noexcept;
    bool CanMatch(Side side, Price price)                        const noexcept;
    bool CanFullyFill(Side side, Price price, Quantity qty)      const noexcept;

    // Scan from current best toward book interior to find next non-empty level.
    // O(spread) ≈ O(1) in practice (spread is typically 1-3 ticks).
    void UpdateBestBid() noexcept;
    void UpdateBestAsk() noexcept;

    // Remove an order from both its price level and the lookup map, then
    // return it to the pool.
    void RemoveOrder(Order* o) noexcept;
};

} // namespace hft
