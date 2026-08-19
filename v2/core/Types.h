#pragma once

#include <cstdint>
#include <limits>
#include <vector>

namespace hft {

// ── Primitive aliases ──────────────────────────────────────────────────────
// Price in integer ticks (e.g. cents).  uint32 → max $42,949,672.95 at $0.01.
using Price    = std::uint32_t;
using Quantity = std::uint32_t;
using OrderId  = std::uint64_t;
using OrderIds = std::vector<OrderId>;

// ── Sentinel values ────────────────────────────────────────────────────────
inline constexpr Price INVALID_PRICE = std::numeric_limits<Price>::max();
inline constexpr Price NO_BID        = 0;

// ── Enums (uint8 to keep Order struct compact) ─────────────────────────────
enum class Side : uint8_t { Buy = 0, Sell = 1 };

enum class OrderType : uint8_t {
    GoodTillCancel = 0,   // rests until explicitly cancelled
    FillAndKill    = 1,   // fill what you can, cancel remainder
    FillOrKill     = 2,   // fill fully or reject entirely
    GoodForDay     = 3,   // cancel at 16:00 local time
    Market         = 4,   // execute at best available price
};

// ── Trade record ───────────────────────────────────────────────────────────
// POD, written into caller-supplied buffer — zero allocation.
struct Trade {
    OrderId  bid_order_id;
    OrderId  ask_order_id;
    Price    price;
    Quantity quantity;
};

} // namespace hft
