#pragma once

// ─────────────────────────────────────────────────────────────────────────────
// CpuUtils — CPU affinity and timing primitives for HFT hot paths.
//
// Usage:
//   PinThreadToCore(3);      // dedicate OS thread to core 3
//   uint64_t t = Rdtsc();    // read CPU timestamp counter (~5 ns overhead)
//   uint64_t ns = TscToNs(t2 - t1);  // convert tsc delta to nanoseconds
// ─────────────────────────────────────────────────────────────────────────────

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <cstdint>
#include <cstddef>
#include <pthread.h>
#include <sched.h>
#include <stdexcept>
#include <string>
#include <ctime>

namespace hft {

// ── Core Pinning ─────────────────────────────────────────────────────────────

// Pin the calling thread to a single logical CPU core.
// Throws std::runtime_error if the syscall fails.
inline void PinThreadToCore(int core_id) {
    cpu_set_t cpuset;
    CPU_ZERO(&cpuset);
    CPU_SET(core_id, &cpuset);
    int rc = pthread_setaffinity_np(pthread_self(), sizeof(cpuset), &cpuset);
    if (rc != 0)
        throw std::runtime_error("pthread_setaffinity_np failed: core " +
                                 std::to_string(core_id));
}

// Returns the number of logical CPUs available.
inline int NumCpus() noexcept {
    return static_cast<int>(sysconf(_SC_NPROCESSORS_ONLN));
}

// ── RDTSC — cycle-accurate timestamp (~5 ns overhead) ────────────────────────
//
// RDTSC reads the CPU's Time Stamp Counter.
// On modern x86 with invariant TSC (all post-2008 CPUs), the counter ticks
// at a fixed frequency regardless of CPU frequency scaling.
//
// Prefer this over clock_gettime() for latency measurement — it costs ~5 ns
// vs ~25 ns for a VDSO-backed clock_gettime call.

[[nodiscard]] inline uint64_t Rdtsc() noexcept {
#if defined(__x86_64__) || defined(__i386__)
    uint32_t lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi) :: "memory");
    return (static_cast<uint64_t>(hi) << 32) | lo;
#else
    // ARM / other: fall back to CLOCK_MONOTONIC_RAW
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC_RAW, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * 1'000'000'000ULL +
           static_cast<uint64_t>(ts.tv_nsec);
#endif
}

// Use RDTSCP instead to prevent instruction reordering across the fence.
// Slightly higher overhead (~7 ns) but more accurate for latency measurement.
[[nodiscard]] inline uint64_t Rdtscp() noexcept {
#if defined(__x86_64__) || defined(__i386__)
    uint32_t lo, hi, aux;
    __asm__ volatile("rdtscp" : "=a"(lo), "=d"(hi), "=c"(aux) :: "memory");
    return (static_cast<uint64_t>(hi) << 32) | lo;
#else
    return Rdtsc();
#endif
}

// ── TSC → Nanoseconds conversion ─────────────────────────────────────────────
//
// Calibrates TSC frequency by comparing against CLOCK_MONOTONIC_RAW.
// Call once at startup; the result is stable on invariant-TSC systems.

inline double CalibrateNsPerTick(uint64_t sleep_ns = 10'000'000ULL) {
    struct timespec ts { 0, static_cast<long>(sleep_ns) };

    uint64_t tsc_start = Rdtscp();
    clock_nanosleep(CLOCK_MONOTONIC, 0, &ts, nullptr);
    uint64_t tsc_end = Rdtscp();

    return static_cast<double>(sleep_ns) /
           static_cast<double>(tsc_end - tsc_start);
}

// Convert a TSC tick delta to nanoseconds given ns_per_tick calibration.
inline uint64_t TscDeltaToNs(uint64_t tsc_delta, double ns_per_tick) noexcept {
    return static_cast<uint64_t>(static_cast<double>(tsc_delta) * ns_per_tick);
}

// ── Latency Histogram ────────────────────────────────────────────────────────
//
// Lock-free, single-writer histogram.  Records latency samples into
// power-of-2 buckets.  Call Report() to get p50/p99/p999 statistics.

class LatencyHistogram {
public:
    static constexpr std::size_t NUM_BUCKETS = 64; // covers 1ns – ~9.2 seconds in ticks

    void Record(uint64_t latency_ns) noexcept {
        ++total_;
        sum_ += latency_ns;
        if (latency_ns < min_) min_ = latency_ns;
        if (latency_ns > max_) max_ = latency_ns;

        // Bucket = floor(log2(latency_ns + 1)), clamped to NUM_BUCKETS-1.
        int bucket = latency_ns == 0 ? 0
                     : 63 - __builtin_clzll(latency_ns + 1);
        if (bucket >= static_cast<int>(NUM_BUCKETS))
            bucket = NUM_BUCKETS - 1;
        ++buckets_[bucket];
    }

    // Returns the approximate Nth percentile latency in nanoseconds.
    uint64_t Percentile(double pct) const noexcept {
        if (total_ == 0) return 0;
        uint64_t target = static_cast<uint64_t>(pct / 100.0 * total_);
        uint64_t cumul  = 0;
        for (std::size_t b = 0; b < NUM_BUCKETS; ++b) {
            cumul += buckets_[b];
            if (cumul > target)
                return static_cast<uint64_t>(1) << b; // bucket midpoint
        }
        return max_;
    }

    uint64_t Count()   const noexcept { return total_; }
    uint64_t Min()     const noexcept { return min_; }
    uint64_t Max()     const noexcept { return max_; }
    double   Mean()    const noexcept {
        return total_ ? static_cast<double>(sum_) / total_ : 0.0;
    }

    void Reset() noexcept {
        total_ = sum_ = 0;
        min_ = std::numeric_limits<uint64_t>::max();
        max_ = 0;
        for (auto& b : buckets_) b = 0;
    }

private:
    uint64_t total_{0};
    uint64_t sum_{0};
    uint64_t min_{std::numeric_limits<uint64_t>::max()};
    uint64_t max_{0};
    uint64_t buckets_[NUM_BUCKETS]{};
};

} // namespace hft
