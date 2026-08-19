#pragma once

#include <cstdint>
#include <cstddef>
#include <cassert>
#include <climits>

namespace hft {

// ─────────────────────────────────────────────────────────────────────────────
// PriceBitmap — O(1) "find next non-empty price level" using 64-bit words.
//
// Problem: After a price level empties, UpdateBestBid/Ask must scan linearly
// to find the next non-empty level.  In a deep book this could be many levels.
//
// Solution: Maintain a hierarchy of 64-bit bitmaps.
//   Level 0 (L0): one bit per price (1 = level has orders).
//               → MAX_PRICE / 64 words.
//   Level 1 (L1): one bit per L0 word (1 = that word has any set bits).
//               → MAX_PRICE / 64 / 64 words = MAX_PRICE / 4096.
//
// Finding next set bit: inspect L1 word → BSF/BSR on one word → inspect L0
// word → BSF/BSR → done.  Total: 2 x 64-bit operations = O(1).
//
// For bid (highest set bit): use __builtin_clzll.
// For ask (lowest set bit):  use __builtin_ctzll.
//
// Memory: 1M-price book → L0 = 16K words (128 KB), L1 = 256 words (2 KB).
// ─────────────────────────────────────────────────────────────────────────────
class PriceBitmap {
public:
    static constexpr std::size_t BITS_PER_WORD = 64;

    explicit PriceBitmap(std::size_t max_price)
        : max_price_(max_price)
        , l0_words_((max_price + BITS_PER_WORD) / BITS_PER_WORD)
        , l1_words_((l0_words_ + BITS_PER_WORD - 1) / BITS_PER_WORD)
        , l0_(new uint64_t[l0_words_]())   // zero-initialised
        , l1_(new uint64_t[l1_words_]())
    {}

    // ── O(1) set price as active ───────────────────────────────────────────
    void Set(std::size_t price) noexcept {
        const std::size_t w0 = price / BITS_PER_WORD;
        const std::size_t b0 = price % BITS_PER_WORD;
        l0_[w0] |= (uint64_t{1} << b0);

        const std::size_t w1 = w0 / BITS_PER_WORD;
        const std::size_t b1 = w0 % BITS_PER_WORD;
        l1_[w1] |= (uint64_t{1} << b1);
    }

    // ── O(1) clear price as active ────────────────────────────────────────
    void Clear(std::size_t price) noexcept {
        const std::size_t w0 = price / BITS_PER_WORD;
        const std::size_t b0 = price % BITS_PER_WORD;
        l0_[w0] &= ~(uint64_t{1} << b0);

        // If L0 word is now empty, clear L1 bit.
        if (l0_[w0] == 0) {
            const std::size_t w1 = w0 / BITS_PER_WORD;
            const std::size_t b1 = w0 % BITS_PER_WORD;
            l1_[w1] &= ~(uint64_t{1} << b1);
        }
    }

    // ── O(1) find highest set bit (best bid) ──────────────────────────────
    // Returns max_price + 1 if no bits are set.
    std::size_t FindHighest() const noexcept {
        // Scan L1 from the high end.
        for (int w1 = static_cast<int>(l1_words_) - 1; w1 >= 0; --w1) {
            if (l1_[w1] == 0) continue;
            // Highest set bit in l1_[w1].
            int b1 = 63 - __builtin_clzll(l1_[w1]);
            std::size_t w0 = static_cast<std::size_t>(w1) * BITS_PER_WORD + b1;
            // Highest set bit in l0_[w0].
            int b0 = 63 - __builtin_clzll(l0_[w0]);
            return w0 * BITS_PER_WORD + static_cast<std::size_t>(b0);
        }
        return max_price_ + 1; // sentinel: no bids
    }

    // ── O(1) find lowest set bit (best ask) ───────────────────────────────
    // Returns max_price + 1 if no bits are set.
    std::size_t FindLowest() const noexcept {
        for (std::size_t w1 = 0; w1 < l1_words_; ++w1) {
            if (l1_[w1] == 0) continue;
            int b1 = __builtin_ctzll(l1_[w1]);
            std::size_t w0 = w1 * BITS_PER_WORD + static_cast<std::size_t>(b1);
            int b0 = __builtin_ctzll(l0_[w0]);
            return w0 * BITS_PER_WORD + static_cast<std::size_t>(b0);
        }
        return max_price_ + 1;
    }

    bool Any() const noexcept {
        for (std::size_t i = 0; i < l1_words_; ++i)
            if (l1_[i]) return true;
        return false;
    }

    void ResetAll() noexcept {
        for (std::size_t i = 0; i < l0_words_; ++i) l0_[i] = 0;
        for (std::size_t i = 0; i < l1_words_; ++i) l1_[i] = 0;
    }

private:
    std::size_t             max_price_;
    std::size_t             l0_words_;
    std::size_t             l1_words_;
    std::unique_ptr<uint64_t[]> l0_;
    std::unique_ptr<uint64_t[]> l1_;
};

} // namespace hft
