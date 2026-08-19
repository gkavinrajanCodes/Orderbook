#pragma once

#include "Order.h"
#include <cstdlib>
#include <stdexcept>
#include <new>

namespace hft {

// ─────────────────────────────────────────────────────────────────────────────
// OrderPool — slab allocator for Order objects.
//
// Strategy:
//  • One large aligned allocation at construction time (e.g. 1M orders = 64 MB).
//  • Free list threaded through the Order::next pointer (intrusive freelist).
//  • Allocate() / Free() are O(1) pointer operations — zero malloc in hot path.
//  • Pool is NOT thread-safe by design: the matching thread is the sole owner.
//    Inter-thread handoff happens via the SPSC queue (OrderCommand), not via the pool.
// ─────────────────────────────────────────────────────────────────────────────
class OrderPool {
public:
    static constexpr std::size_t DEFAULT_CAPACITY = 1u << 20; // 1 048 576 orders ≈ 64 MB

    explicit OrderPool(std::size_t capacity = DEFAULT_CAPACITY)
        : capacity_(capacity)
    {
        // Single large aligned allocation — never repeated.
        void* mem = std::aligned_alloc(64, capacity * sizeof(Order));
        if (!mem) throw std::bad_alloc{};
        pool_ = static_cast<Order*>(mem);

        // Build intrusive free list: each slot's next → next free slot.
        for (std::size_t i = 0; i < capacity - 1; ++i)
            pool_[i].next = &pool_[i + 1];
        pool_[capacity - 1].next = nullptr;

        free_head_  = pool_;
        free_count_ = capacity;
    }

    ~OrderPool() noexcept { std::free(pool_); }

    // Non-copyable / non-movable: raw pointers into pool_ would dangle.
    OrderPool(const OrderPool&)            = delete;
    OrderPool& operator=(const OrderPool&) = delete;

    // ── O(1) allocation ───────────────────────────────────────────────────
    [[nodiscard]] Order* Allocate() noexcept {
        if (!free_head_) [[unlikely]] return nullptr;
        Order* o    = free_head_;
        free_head_  = o->next;
        o->next     = nullptr; // clear freelist link before handing out
        --free_count_;
        return o;
    }

    // ── O(1) deallocation ─────────────────────────────────────────────────
    void Free(Order* o) noexcept {
        o->next    = free_head_;
        free_head_ = o;
        ++free_count_;
    }

    // ── Statistics ────────────────────────────────────────────────────────
    std::size_t Capacity()   const noexcept { return capacity_; }
    std::size_t FreeCount()  const noexcept { return free_count_; }
    std::size_t UsedCount()  const noexcept { return capacity_ - free_count_; }
    bool        Exhausted()  const noexcept { return free_head_ == nullptr; }

private:
    Order*      pool_      {nullptr};
    Order*      free_head_ {nullptr};
    std::size_t free_count_{0};
    std::size_t capacity_  {0};
};

} // namespace hft
