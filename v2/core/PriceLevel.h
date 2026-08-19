#pragma once

#include "Order.h"

namespace hft {

// ─────────────────────────────────────────────────────────────────────────────
// PriceLevel — FIFO queue of orders resting at a single price point.
//
// Design:
//  • Intrusive doubly-linked list: the Order itself is the list node.
//    Push is O(1) append to tail (time priority preserved).
//    Remove is O(1) given the Order* (used for cancel).
//  • Aggregate stats (total_qty, order_count) maintained inline — no scan needed.
//  • alignas(64): one cache-line per level; array of levels stays cache-friendly.
//
// Size: 8+8+4+4+4+36 = 64 bytes.
// ─────────────────────────────────────────────────────────────────────────────
struct alignas(64) PriceLevel {
    Order*   head{nullptr};      //  8  front of queue (oldest / next to match)
    Order*   tail{nullptr};      //  8  back of queue  (newest / last inserted)
    Quantity total_qty{0};       //  4  sum of remaining quantities
    uint32_t order_count{0};     //  4  number of resting orders
    Price    price{0};           //  4  the price this level represents
    uint8_t  _pad[36]{};         // 36  pad to 64 bytes

    bool Empty() const noexcept { return head == nullptr; }

    // ── O(1) append (maintains time priority) ─────────────────────────────
    void Push(Order* o) noexcept {
        o->prev = tail;
        o->next = nullptr;
        if (tail) tail->next = o; else head = o;
        tail       = o;
        total_qty += o->remaining_qty;
        ++order_count;
    }

    // ── O(1) remove front (used after full fill of head order) ────────────
    Order* PopFront() noexcept {
        if (!head) return nullptr;
        Order* o = head;
        head = o->next;
        if (head) head->prev = nullptr; else tail = nullptr;
        o->next = o->prev = nullptr;
        // NOTE: caller adjusts total_qty via ReduceQty before calling PopFront
        //       when a partial fill occurs; full-fill callers pass remaining=0.
        --order_count;
        return o;
    }

    // ── O(1) remove arbitrary node (cancel) ───────────────────────────────
    void Remove(Order* o) noexcept {
        if (o->prev) o->prev->next = o->next; else head = o->next;
        if (o->next) o->next->prev = o->prev; else tail = o->prev;
        o->prev = o->next = nullptr;
        total_qty  -= o->remaining_qty;
        --order_count;
    }

    // ── Reduce aggregate qty without removing order (partial fill) ─────────
    void ReduceQty(Quantity qty) noexcept { total_qty -= qty; }

    // ── Full reset (used when level goes empty) ────────────────────────────
    void Reset() noexcept {
        head = tail   = nullptr;
        total_qty     = 0;
        order_count   = 0;
    }
};

static_assert(sizeof(PriceLevel)  == 64, "PriceLevel must be one cache line");
static_assert(alignof(PriceLevel) == 64, "PriceLevel must be cache-line aligned");

} // namespace hft
