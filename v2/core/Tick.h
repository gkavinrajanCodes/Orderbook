#pragma once
#include <cstdint>
#include "Types.h"

namespace hft {

#pragma pack(push, 1)
struct Tick {
    uint64_t timestamp_ms; // 8 bytes
    Price    price;        // 4 bytes (uint32_t)
    Quantity quantity;     // 4 bytes (uint32_t)
    uint8_t  is_buy;       // 1 byte
};
#pragma pack(pop)

// Ensure it's exactly 17 bytes to maximize storage efficiency
static_assert(sizeof(Tick) == 17, "Tick struct must be tightly packed to 17 bytes");

} // namespace hft
