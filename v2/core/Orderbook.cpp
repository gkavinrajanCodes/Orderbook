#include "Orderbook.h"

#include <algorithm>
#include <cassert>
#include <cstring>
#include <sys/mman.h>  // mmap, MAP_HUGETLB

namespace hft {

// ─────────────────────────────────────────────────────────────────────────────
// Construction / Destruction
// ─────────────────────────────────────────────────────────────────────────────
Orderbook::Orderbook(Config cfg)
    : max_price_(cfg.max_price)
    , huge_pages_(cfg.huge_pages)
    , pool_(cfg.pool_size)
    , bid_map_(static_cast<std::size_t>(cfg.max_price) + 1)
    , ask_map_(static_cast<std::size_t>(cfg.max_price) + 1)
    , order_map_(cfg.pool_size)
{
    const std::size_t n    = static_cast<std::size_t>(max_price_) + 1;
    const std::size_t bytes = n * sizeof(PriceLevel);

    if (huge_pages_) {
        // Try 2MB huge pages for TLB efficiency on large price ranges.
        void* bm = mmap(nullptr, bytes, PROT_READ|PROT_WRITE,
                        MAP_PRIVATE|MAP_ANONYMOUS|MAP_HUGETLB, -1, 0);
        void* am = mmap(nullptr, bytes, PROT_READ|PROT_WRITE,
                        MAP_PRIVATE|MAP_ANONYMOUS|MAP_HUGETLB, -1, 0);
        if (bm == MAP_FAILED || am == MAP_FAILED) {
            // Fall back to standard allocation.
            if (bm != MAP_FAILED) munmap(bm, bytes);
            if (am != MAP_FAILED) munmap(am, bytes);
            huge_pages_ = false;
        } else {
            bids_.reset(new(bm) PriceLevel[n]);
            asks_.reset(new(am) PriceLevel[n]);
        }
    }
    if (!huge_pages_) {
        bids_ = std::make_unique<PriceLevel[]>(n);
        asks_ = std::make_unique<PriceLevel[]>(n);
    }

    for (Price p = 0; p <= max_price_; ++p) {
        bids_[p].price = p;
        asks_[p].price = p;
    }
}

void Orderbook::Reset() noexcept {
    const std::size_t n = static_cast<std::size_t>(max_price_) + 1;
    for (std::size_t i = 0; i < n; ++i) {
        bids_[i].Reset();
        asks_[i].Reset();
    }
    bid_map_.ResetAll();
    ask_map_.ResetAll();
    order_map_.Clear();
    best_bid_ = NO_BID;
    best_ask_ = INVALID_PRICE;
    const std::size_t cap = pool_.Capacity();
    pool_.~OrderPool();
    new (&pool_) OrderPool(cap);
}


// ─────────────────────────────────────────────────────────────────────────────
// Internal helpers
// ─────────────────────────────────────────────────────────────────────────────

// O(1) via two-level bitmap.
void Orderbook::UpdateBestBid() noexcept {
    std::size_t h = bid_map_.FindHighest();
    best_bid_ = (h <= max_price_) ? static_cast<Price>(h) : NO_BID;
}

void Orderbook::UpdateBestAsk() noexcept {
    std::size_t l = ask_map_.FindLowest();
    best_ask_ = (l <= max_price_) ? static_cast<Price>(l) : INVALID_PRICE;
}

bool Orderbook::CanMatch(Side side, Price price) const noexcept {
    if (side == Side::Buy)
        return HasAsks() && price >= best_ask_;
    else
        return HasBids() && price <= best_bid_;
}

bool Orderbook::CanFullyFill(Side side, Price price, Quantity qty) const noexcept {
    if (!CanMatch(side, price)) return false;

    Quantity available = 0;
    if (side == Side::Buy) {
        // Accumulate ask-side liquidity from best_ask_ up to price.
        for (Price p = best_ask_; p <= price && p <= max_price_; ++p) {
            if (asks_[p].Empty()) continue;
            available += asks_[p].total_qty;
            if (available >= qty) return true;
        }
    } else {
        // Accumulate bid-side liquidity from best_bid_ down to price.
        for (Price p = best_bid_; p >= price && p > NO_BID; --p) {
            if (bids_[p].Empty()) continue;
            available += bids_[p].total_qty;
            if (available >= qty) return true;
        }
    }
    return false;
}

void Orderbook::RemoveOrder(Order* o) noexcept {
    if (o->side == Side::Buy)
        bids_[o->price].Remove(o);
    else
        asks_[o->price].Remove(o);

    order_map_.Erase(o->order_id);
    pool_.Free(o);
}

// ─────────────────────────────────────────────────────────────────────────────
// MatchOrders — inner matching loop (no locks, no allocation).
// Returns number of trades written to buf.
// ─────────────────────────────────────────────────────────────────────────────
int Orderbook::MatchOrders(Trade* buf, int buf_size) noexcept {
    int count = 0;

    while (HasBids() && HasAsks() && best_bid_ >= best_ask_) {
        PriceLevel& bid_lvl = bids_[best_bid_];
        PriceLevel& ask_lvl = asks_[best_ask_];

        // Both levels must be non-empty for a match to occur.
        // (UpdateBest* keeps best_bid_/best_ask_ pointing at non-empty levels.)
        while (!bid_lvl.Empty() && !ask_lvl.Empty()) {
            Order* bid = bid_lvl.head;
            Order* ask = ask_lvl.head;

            const Quantity qty        = std::min(bid->remaining_qty, ask->remaining_qty);
            const Price    exec_price = ask->price; // passive order sets price

            // Update order quantities.
            bid->Fill(qty);
            ask->Fill(qty);
            bid_lvl.ReduceQty(qty);
            ask_lvl.ReduceQty(qty);

            // Record trade (if buffer has space).
            if (count < buf_size) {
                buf[count++] = Trade{bid->order_id, ask->order_id, exec_price, qty};
            }

            // Remove fully filled orders.
            if (bid->IsFilled()) {
                bid_lvl.PopFront();
                order_map_.Erase(bid->order_id);
                pool_.Free(bid);
            }
            if (ask->IsFilled()) {
                ask_lvl.PopFront();
                order_map_.Erase(ask->order_id);
                pool_.Free(ask);
            }
        }

        // Advance best prices if a level is now empty — bitmap O(1).
        if (bid_lvl.Empty()) {
            bid_map_.Clear(best_bid_);
            UpdateBestBid();
        }
        if (ask_lvl.Empty()) {
            ask_map_.Clear(best_ask_);
            UpdateBestAsk();
        }

        // If the levels that just emptied were at the spread, re-check.
        // The while condition handles this on the next iteration.
    }

    return count;
}

// ─────────────────────────────────────────────────────────────────────────────
// AddOrder
// ─────────────────────────────────────────────────────────────────────────────
int Orderbook::AddOrder(OrderId id, Side side, OrderType type,
                        Price price, Quantity qty,
                        Trade* trade_buf, int buf_size) noexcept
{
    // ── Validate ──────────────────────────────────────────────────────────
    if (price > max_price_) [[unlikely]] return -1;
    if (qty == 0)           [[unlikely]] return -1;
    if (order_map_.Find(id)) [[unlikely]] return -1; // duplicate

    // ── Market order: convert to limit at best available price ────────────
    if (type == OrderType::Market) {
        if (side == Side::Buy) {
            if (!HasAsks()) return 0; // no liquidity; market order rejected
            price = best_ask_;
        } else {
            if (!HasBids()) return 0;
            price = best_bid_;
        }
        type = OrderType::GoodTillCancel;
    }

    // ── FOK: reject if we cannot fill the full quantity ───────────────────
    if (type == OrderType::FillOrKill && !CanFullyFill(side, price, qty))
        return 0;

    // ── FAK: reject silently if no immediate match ─────────────────────────
    if (type == OrderType::FillAndKill && !CanMatch(side, price))
        return 0;

    // ── Allocate from pool (zero malloc) ──────────────────────────────────
    Order* o = pool_.Allocate();
    if (!o) [[unlikely]] return -1; // pool exhausted (should not happen in normal operation)
    o->Init(id, type, side, price, qty);

    // ── Insert into price level + maintain bitmap ──────────────────────────
    if (side == Side::Buy) {
        bids_[price].Push(o);
        bid_map_.Set(price);
        if (price > best_bid_) best_bid_ = price;
    } else {
        asks_[price].Push(o);
        ask_map_.Set(price);
        if (price < best_ask_) best_ask_ = price;
    }

    // ── Register in lookup map ─────────────────────────────────────────────
    order_map_.Insert(id, o);

    // ── Match ──────────────────────────────────────────────────────────────
    int trades = MatchOrders(trade_buf, buf_size);

    // ── FAK cleanup: cancel any unfilled remainder ─────────────────────────
    if (type == OrderType::FillAndKill) {
        Order* rem = order_map_.Find(id);
        if (rem) {
            if (rem->side == Side::Buy)
                bids_[rem->price].Remove(rem);
            else
                asks_[rem->price].Remove(rem);
            order_map_.Erase(id);
            pool_.Free(rem);
        }
    }

    return trades;
}

// ─────────────────────────────────────────────────────────────────────────────
// CancelOrder
// ─────────────────────────────────────────────────────────────────────────────
bool Orderbook::CancelOrder(OrderId id) noexcept {
    Order* o = order_map_.Find(id);
    if (!o) return false;

    const Price p = o->price;
    const Side  s = o->side;

    if (s == Side::Buy) {
        bids_[p].Remove(o);
        if (bids_[p].Empty()) {
            bid_map_.Clear(p);
            if (p == best_bid_) UpdateBestBid();
        }
    } else {
        asks_[p].Remove(o);
        if (asks_[p].Empty()) {
            ask_map_.Clear(p);
            if (p == best_ask_) UpdateBestAsk();
        }
    }

    order_map_.Erase(id);
    pool_.Free(o);
    return true;
}

// ─────────────────────────────────────────────────────────────────────────────
// ModifyOrder — cancel + re-add (preserves order semantics).
// The new order is appended to the tail of the new price level,
// losing time priority (standard exchange behaviour for price changes).
// ─────────────────────────────────────────────────────────────────────────────
int Orderbook::ModifyOrder(OrderId id, Price new_price, Quantity new_qty,
                            Trade* trade_buf, int buf_size) noexcept
{
    Order* o = order_map_.Find(id);
    if (!o) return -1;

    const OrderType type = o->type;
    const Side      side = o->side;

    CancelOrder(id);
    return AddOrder(id, side, type, new_price, new_qty, trade_buf, buf_size);
}

// ─────────────────────────────────────────────────────────────────────────────
// Queries
// ─────────────────────────────────────────────────────────────────────────────
Quantity Orderbook::BidQtyAt(Price p) const noexcept {
    if (p > max_price_) return 0;
    return bids_[p].total_qty;
}

Quantity Orderbook::AskQtyAt(Price p) const noexcept {
    if (p > max_price_) return 0;
    return asks_[p].total_qty;
}

std::size_t Orderbook::BidLevels() const noexcept {
    std::size_t n = 0;
    for (Price p = best_bid_; p > NO_BID; --p)
        if (!bids_[p].Empty()) ++n;
    return n;
}

std::size_t Orderbook::AskLevels() const noexcept {
    std::size_t n = 0;
    for (Price p = best_ask_; p <= max_price_ && best_ask_ != INVALID_PRICE; ++p)
        if (!asks_[p].Empty()) ++n;
    return n;
}

std::size_t Orderbook::OrderCount() const noexcept { return order_map_.Size(); }

} // namespace hft
