#pragma once

#include "Types.h"
#include <cstdint>
#include <cstring>

namespace hft {

// ─────────────────────────────────────────────────────────────────────────────
// Order — exactly one 64-byte cache line.
//
// Design choices:
//  • alignas(64): keeps hot fields on one cache line; avoids false sharing.
//  • Intrusive doubly-linked list (prev/next): orders live directly in the
//    price-level queue with zero additional allocation.
//  • No virtual functions, no inheritance, no std::shared_ptr.
//  • Managed by OrderPool (slab allocator) — never new/delete individually.
// ─────────────────────────────────────────────────────────────────────────────
struct alignas(64) Order {
    // ── Hot fields (first 32 bytes — touched on every match) ──────────────
    Order*    prev{nullptr};          //  8  intrusive list – predecessor
    Order*    next{nullptr};          //  8  intrusive list – successor
    Quantity  remaining_qty{0};       //  4  decremented on each fill
    Price     price{0};               //  4  limit price in ticks
    OrderId   order_id{0};            //  8  unique identifier

    // ── Cold fields (second 32 bytes — read on insert / cancel) ──────────
    Quantity  initial_qty{0};         //  4  original quantity
    OrderType type{OrderType::GoodTillCancel}; // 1
    Side      side{Side::Buy};        //  1
    uint8_t   _pad[2]{};              //  2  explicit padding
    uint64_t  timestamp_ns{0};        //  8  arrival time (CLOCK_MONOTONIC_RAW)
    uint8_t   _reserved[16]{};        // 16  future use (keeps 64-byte size)

    // ── Initialiser (called by pool instead of a constructor) ─────────────
    void Init(OrderId id, OrderType t, Side s,
              Price p, Quantity q, uint64_t ts = 0) noexcept
    {
        order_id      = id;
        type          = t;
        side          = s;
        price         = p;
        initial_qty   = q;
        remaining_qty = q;
        timestamp_ns  = ts;
        prev = next   = nullptr;
    }

    // ── Accessors ─────────────────────────────────────────────────────────
    bool     IsFilled()   const noexcept { return remaining_qty == 0; }
    Quantity FilledQty()  const noexcept { return initial_qty - remaining_qty; }

    // Caller must ensure qty <= remaining_qty.
    void Fill(Quantity qty) noexcept { remaining_qty -= qty; }
};

static_assert(sizeof(Order)  == 64, "Order must be exactly one cache line (64 bytes)");
static_assert(alignof(Order) == 64, "Order must be cache-line aligned");

} // namespace hft
