#pragma once

#include <atomic>
#include <chrono>
#include <vector>
#include <string>
#include "Usings.h"

class OrderbookMetrics {
private:
    // Performance metrics
    std::atomic<uint64_t> orders_processed_{0};
    std::atomic<uint64_t> trades_generated_{0};
    std::atomic<uint64_t> orders_cancelled_{0};
    std::atomic<uint64_t> orders_modified_{0};
    
    // Latency tracking
    std::atomic<uint64_t> total_latency_ns_{0};
    std::atomic<uint64_t> min_latency_ns_{std::numeric_limits<uint64_t>::max()};
    std::atomic<uint64_t> max_latency_ns_{0};
    
    // Throughput tracking
    std::atomic<uint64_t> orders_per_second_{0};
    std::atomic<uint64_t> trades_per_second_{0};
    
    // Error tracking
    std::atomic<uint64_t> invalid_orders_{0};
    std::atomic<uint64_t> rejected_orders_{0};
    
    // Memory usage
    std::atomic<size_t> current_order_count_{0};
    std::atomic<size_t> peak_order_count_{0};
    
    // Timestamp for rate calculations
    std::chrono::steady_clock::time_point last_reset_time_{std::chrono::steady_clock::now()};

public:
    OrderbookMetrics() = default;
    
    // Record operations
    void RecordOrderProcessed(uint64_t latency_ns);
    void RecordTradeGenerated();
    void RecordOrderCancelled();
    void RecordOrderModified();
    void RecordInvalidOrder();
    void RecordRejectedOrder();
    
    // Update counts
    void UpdateOrderCount(size_t current_count);
    
    // Get metrics
    uint64_t GetTotalOrdersProcessed() const { return orders_processed_.load(); }
    uint64_t GetTotalTradesGenerated() const { return trades_generated_.load(); }
    uint64_t GetTotalOrdersCancelled() const { return orders_cancelled_.load(); }
    uint64_t GetTotalOrdersModified() const { return orders_modified_.load(); }
    
    // Latency statistics
    double GetAverageLatency() const;
    uint64_t GetMinLatency() const { return min_latency_ns_.load(); }
    uint64_t GetMaxLatency() const { return max_latency_ns_.load(); }
    
    // Throughput statistics
    uint64_t GetOrdersPerSecond() const { return orders_per_second_.load(); }
    uint64_t GetTradesPerSecond() const { return trades_per_second_.load(); }
    
    // Error statistics
    uint64_t GetInvalidOrders() const { return invalid_orders_.load(); }
    uint64_t GetRejectedOrders() const { return rejected_orders_.load(); }
    
    // Memory statistics
    size_t GetCurrentOrderCount() const { return current_order_count_.load(); }
    size_t GetPeakOrderCount() const { return peak_order_count_.load(); }
    
    // Reset and update rates
    void UpdateRates();
    void Reset();
    
    // Export metrics
    std::string GetMetricsReport() const;
}; 