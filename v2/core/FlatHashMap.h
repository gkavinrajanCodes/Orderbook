#pragma once

#include "Types.h"
#include <cstddef>
#include <cstring>
#include <limits>
#include <memory>
#include <cassert>

namespace hft {

// ─────────────────────────────────────────────────────────────────────────────
// FlatHashMap — open-addressing hash map: OrderId → Order*
//
// Design vs std::unordered_map:
//  • Linear probing on a flat array  → CPU-prefetcher-friendly, no pointer chasing
//  • Backshift deletion               → no tombstones, probe chains stay short
//  • Fibonacci hashing                → excellent distribution for sequential OrderIds
//  • Single heap allocation           → all data in one contiguous block
//  • No rehashing                     → capacity fixed at construction, guaranteed by
//                                       OrderPool::capacity (can't have more live
//                                       orders than pool slots)
//
// Slot layout: 16 bytes, fits two slots per cache line.
// ─────────────────────────────────────────────────────────────────────────────

struct Order; // forward-declared; Order.h included by Orderbook.cpp

class FlatHashMap {
public:
    static constexpr OrderId EMPTY = std::numeric_limits<OrderId>::max();

    struct alignas(16) Slot {
        OrderId key  { EMPTY };
        Order*  value{ nullptr };
    };
    static_assert(sizeof(Slot) == 16);

    explicit FlatHashMap(std::size_t capacity)
        : capacity_(capacity)
        , mask_(capacity - 1)
        , table_(new Slot[capacity])
    {
        assert((capacity & (capacity - 1)) == 0); // must be power-of-2
        // Slot default-member-initialiser sets key=EMPTY, value=nullptr.
        // But new Slot[] value-initialises → key=0, not EMPTY. Force it.
        for (std::size_t i = 0; i < capacity; ++i)
            table_[i].key = EMPTY;
    }

    // ── O(1) amortised insert ─────────────────────────────────────────────
    bool Insert(OrderId key, Order* value) noexcept {
        std::size_t i = slot(key);
        while (table_[i].key != EMPTY) {
            if (table_[i].key == key) return false; // duplicate
            i = next(i);
        }
        table_[i] = { key, value };
        ++size_;
        return true;
    }

    // ── O(1) lookup ───────────────────────────────────────────────────────
    Order* Find(OrderId key) const noexcept {
        std::size_t i = slot(key);
        while (table_[i].key != EMPTY) {
            if (table_[i].key == key) return table_[i].value;
            i = next(i);
        }
        return nullptr;
    }

    // ── O(1) erase with backshift (no tombstones) ─────────────────────────
    bool Erase(OrderId key) noexcept {
        std::size_t i = slot(key);
        while (table_[i].key != EMPTY) {
            if (table_[i].key == key) {
                --size_;
                // Backshift: close the gap by sliding displaced elements back.
                std::size_t gap = i;
                std::size_t j   = next(gap);
                while (table_[j].key != EMPTY) {
                    std::size_t h = slot(table_[j].key);
                    // Should element at j move to gap?
                    // Yes if its home h is NOT strictly between gap and j
                    // (i.e. it got pushed past the gap position).
                    if (!between(gap, j, h)) {
                        table_[gap] = table_[j];
                        gap = j;
                    }
                    j = next(j);
                }
                table_[gap].key   = EMPTY;
                table_[gap].value = nullptr;
                return true;
            }
            i = next(i);
        }
        return false;
    }

    // ── Clear (O(n) but called only on Reset) ─────────────────────────────
    void Clear() noexcept {
        for (std::size_t i = 0; i < capacity_; ++i)
            table_[i].key = EMPTY;
        size_ = 0;
    }

    std::size_t Size()     const noexcept { return size_; }
    std::size_t Capacity() const noexcept { return capacity_; }

private:
    // Fibonacci hashing — excellent distribution for sequential OrderIds.
    // Multiplier = 2^64 / phi  ≈ 11400714819323198485
    std::size_t slot(OrderId key) const noexcept {
        return (static_cast<std::size_t>(key) * 11400714819323198485ULL) & mask_;
    }

    std::size_t next(std::size_t i) const noexcept { return (i + 1) & mask_; }

    // Returns true if h is strictly between gap and j in circular forward order.
    // Used to decide whether to backshift: if h is between gap and j,
    // the element belongs in (gap, j] and does NOT need to move.
    bool between(std::size_t gap, std::size_t j, std::size_t h) const noexcept {
        if (gap < j) return gap < h && h <= j;
        else         return h > gap || h <= j; // wraps around
    }

    std::size_t              capacity_;
    std::size_t              mask_;
    std::size_t              size_{0};
    std::unique_ptr<Slot[]>  table_;
};

} // namespace hft
