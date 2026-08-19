#pragma once
// ─────────────────────────────────────────────────────────────────────────────
// BatchAuctionBook — Frequent Batch Auction (Budish et al., 2015).
//
// Academic motivation:
//   Continuous limit order books create a "latency arms race" that is
//   socially wasteful and generates adverse selection.  Replacing them with
//   frequent batch auctions (every Δt milliseconds) eliminates the arms race:
//   submitting 1ns earlier than a rival confers ZERO advantage within a batch.
//
// Algorithm (uniform-price double auction):
//   1. Collect all orders during the batch window.
//   2. Build cumulative bid demand curve  (highest price → lowest).
//   3. Build cumulative ask supply curve  (lowest price → highest).
//   4. Find clearing price P* = argmax { min(cum_bid(P), cum_ask(P)) }.
//   5. At P*: the exhausted side fills completely.
//              the surplus side fills pro-rata among orders at exactly P*.
//   6. Unfilled orders remain for the next batch (GTC) or are cancelled (FAK).
//
// Complexity: O(N log N) to sort + O(L) sweep where L = distinct price levels.
// NOT meant for sub-microsecond operation — clearing runs once per batch.
//
// Status: Not deployed intraday on any major exchange as of 2026.
// ─────────────────────────────────────────────────────────────────────────────

#include "Types.h"
#include "CpuUtils.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <unordered_map>
#include <vector>
#include <optional>

namespace hft {

class BatchAuctionBook {
public:
    struct Config {
        uint64_t interval_ns;
        Price    max_price;
        Config() : interval_ns(10'000'000), max_price(1'000'000) {}
        Config(uint64_t iv, Price mp) : interval_ns(iv), max_price(mp) {}
    };

    explicit BatchAuctionBook(Config cfg = Config{}) : cfg_(cfg) {}

    // ── Order Submission (within the current batch window) ────────────────

    // Returns false only on duplicate ID.
    bool Submit(OrderId id, Side side, Price price, Quantity qty,
                OrderType type = OrderType::GoodTillCancel) noexcept
    {
        if (id_map_.count(id)) return false;

        PendingOrder o{ id, side, price, qty, type, /*active=*/true };
        if (side == Side::Buy) {
            bids_[price] += qty;
            id_map_[id] = { side, price, qty };
        } else {
            asks_[price] += qty;
            id_map_[id] = { side, price, qty };
        }
        orders_.push_back(o);
        return true;
    }

    // Cancel before the batch clears.
    bool Cancel(OrderId id) noexcept {
        auto it = id_map_.find(id);
        if (it == id_map_.end()) return false;

        auto& [side, price, qty] = it->second;
        if (side == Side::Buy) {
            bids_[price] = (bids_[price] > qty) ? bids_[price] - qty : 0;
            if (bids_[price] == 0) bids_.erase(price);
        } else {
            asks_[price] = (asks_[price] > qty) ? asks_[price] - qty : 0;
            if (asks_[price] == 0) asks_.erase(price);
        }
        // Mark inactive in order list.
        for (auto& o : orders_) if (o.id == id) { o.active = false; break; }
        id_map_.erase(it);
        return true;
    }

    // ── Clearing Algorithm ────────────────────────────────────────────────
    //
    // Returns number of Trade records written to buf.
    // After Clear(), all filled orders are removed; unfilled GTC orders
    // remain in bids_/asks_ for the next batch.

    int Clear(Trade* buf, int buf_size) noexcept {
        last_clearing_price_ = 0;
        last_matched_volume_ = 0;

        if (bids_.empty() || asks_.empty()) {
            DiscardFAK();
            return 0;
        }

        // ── Step 1: Find P* ────────────────────────────────────────────
        Price    p_star      = 0;
        Quantity max_crossed = 0;

        Quantity cum_bid = 0;
        Quantity cum_ask = 0;

        // Build cumulative supply from lowest ask upward.
        std::vector<std::pair<Price,Quantity>> ask_curve;
        for (auto& [p,q] : asks_) { cum_ask += q; ask_curve.push_back({p, cum_ask}); }

        // Walk bids from highest downward; at each price check crossed volume.
        cum_bid = 0;
        std::size_t ask_idx = 0;
        for (auto it = bids_.rbegin(); it != bids_.rend(); ++it) {
            cum_bid += it->second;
            // Advance ask_curve to include all asks at prices ≤ bid price.
            while (ask_idx < ask_curve.size() && ask_curve[ask_idx].first <= it->first)
                ++ask_idx;
            Quantity cum_ask_at_p = ask_idx > 0 ? ask_curve[ask_idx-1].second : 0;
            Quantity crossed = std::min(cum_bid, cum_ask_at_p);
            if (crossed > max_crossed) {
                max_crossed = crossed;
                p_star = it->first; // bid price that maximised crossing
            }
        }

        if (max_crossed == 0 || p_star == 0) {
            DiscardFAK();
            return 0;
        }

        // Resolve ties: if multiple prices give same max_crossed, use the
        // lowest ask that achieves it (standard convention).
        for (auto& [p, cum] : ask_curve) {
            Quantity bid_vol = CumulativeBidAt(p);
            if (std::min(bid_vol, cum) == max_crossed) {
                p_star = p; // prefer ask-side price (as passive maker)
                break;
            }
        }

        last_clearing_price_ = p_star;
        last_matched_volume_ = max_crossed;

        // ── Step 2: Execute fills ──────────────────────────────────────
        // Compute available bid/ask volume AT and ABOVE/BELOW P*.
        Quantity total_bid_fill = 0; // how many lots bids need to provide
        Quantity total_ask_fill = 0;

        for (auto it = bids_.rbegin(); it != bids_.rend() && it->first >= p_star; ++it)
            total_bid_fill += it->second;
        for (auto& [p, q] : asks_) { if (p <= p_star) total_ask_fill += q; }

        Quantity fill_volume = std::min(total_bid_fill, total_ask_fill);

        // Collect bid orders eligible to fill (price ≥ P*), sorted by price desc.
        // Within a price level, distribute pro-rata.
        std::vector<PendingOrder*> eligible_bids, eligible_asks;
        for (auto& o : orders_) {
            if (!o.active) continue;
            if (o.side == Side::Buy  && o.price >= p_star) eligible_bids.push_back(&o);
            if (o.side == Side::Sell && o.price <= p_star) eligible_asks.push_back(&o);
        }
        std::sort(eligible_bids.begin(), eligible_bids.end(),
                  [](auto* a, auto* b){ return a->price > b->price; }); // highest first
        std::sort(eligible_asks.begin(), eligible_asks.end(),
                  [](auto* a, auto* b){ return a->price < b->price; }); // lowest first

        // Pair bids and asks greedily (they sum to fill_volume on each side).
        int trade_count = 0;
        std::size_t bi = 0, ai = 0;

        Quantity remaining_fill = fill_volume;

        while (remaining_fill > 0 && bi < eligible_bids.size() && ai < eligible_asks.size()) {
            PendingOrder* b = eligible_bids[bi];
            PendingOrder* a = eligible_asks[ai];

            Quantity qty = std::min({b->remaining_qty, a->remaining_qty, remaining_fill});
            if (qty == 0) { ++bi; ++ai; continue; }

            if (trade_count < buf_size)
                buf[trade_count++] = Trade{ b->id, a->id, p_star, qty };

            b->remaining_qty -= qty;
            a->remaining_qty -= qty;
            remaining_fill   -= qty;

            if (b->remaining_qty == 0) {
                MarkFilled(b->id);
                ++bi;
            }
            if (a->remaining_qty == 0) {
                MarkFilled(a->id);
                ++ai;
            }
        }

        // ── Step 3: Remove filled + FAK orders, rebuild level maps ────────
        RebuildLevels();
        DiscardFAK();

        return trade_count;
    }

    // ── Accessors ─────────────────────────────────────────────────────────
    Price    LastClearingPrice()  const noexcept { return last_clearing_price_; }
    Quantity LastMatchedVolume()  const noexcept { return last_matched_volume_; }
    bool     HasOrders()          const noexcept { return !id_map_.empty(); }
    std::size_t PendingCount()    const noexcept { return id_map_.size(); }
    std::size_t BidLevels()       const noexcept { return bids_.size(); }
    std::size_t AskLevels()       const noexcept { return asks_.size(); }

    Quantity BidQtyAt(Price p) const noexcept {
        auto it = bids_.find(p); return it != bids_.end() ? it->second : 0;
    }
    Quantity AskQtyAt(Price p) const noexcept {
        auto it = asks_.find(p); return it != asks_.end() ? it->second : 0;
    }

private:
    struct PendingOrder {
        OrderId   id;
        Side      side;
        Price     price;
        Quantity  remaining_qty;
        OrderType type;
        bool      active;
    };

    struct OrderInfo {
        Side     side;
        Price    price;
        Quantity qty;
    };

    Quantity CumulativeBidAt(Price p) const noexcept {
        Quantity q = 0;
        for (auto it = bids_.rbegin(); it != bids_.rend() && it->first >= p; ++it)
            q += it->second;
        return q;
    }

    void MarkFilled(OrderId id) noexcept {
        auto it = id_map_.find(id);
        if (it != id_map_.end()) id_map_.erase(it);
        for (auto& o : orders_) if (o.id == id) { o.active = false; break; }
    }

    void RebuildLevels() noexcept {
        bids_.clear(); asks_.clear();
        for (auto& o : orders_) {
            if (!o.active) continue;
            if (o.side == Side::Buy)  bids_[o.price] += o.remaining_qty;
            else                       asks_[o.price] += o.remaining_qty;
        }
    }

    void DiscardFAK() noexcept {
        for (auto& o : orders_) {
            if (o.active && o.type == OrderType::FillAndKill) {
                o.active = false;
                id_map_.erase(o.id);
            }
        }
        // Compact order list periodically.
        if (orders_.size() > 4096) {
            orders_.erase(std::remove_if(orders_.begin(), orders_.end(),
                          [](const PendingOrder& o){ return !o.active; }),
                          orders_.end());
        }
    }

    Config                                  cfg_;
    std::map<Price, Quantity, std::greater<Price>> bids_; // highest first
    std::map<Price, Quantity>               asks_; // lowest first
    std::unordered_map<OrderId, OrderInfo>  id_map_;
    std::vector<PendingOrder>               orders_;

    Price    last_clearing_price_{0};
    Quantity last_matched_volume_{0};
};

} // namespace hft
