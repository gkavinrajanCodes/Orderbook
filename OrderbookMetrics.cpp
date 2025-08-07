#include "OrderbookMetrics.h"
#include <sstream>
#include <iomanip>
#include <algorithm>

void OrderbookMetrics::RecordOrderProcessed(uint64_t latency_ns)
{
    orders_processed_.fetch_add(1);
    total_latency_ns_.fetch_add(latency_ns);
    
    // Update min/max latency
    uint64_t current_min = min_latency_ns_.load();
    while (latency_ns < current_min && 
           !min_latency_ns_.compare_exchange_weak(current_min, latency_ns)) {
        // Retry if another thread updated min_latency_ns_
    }
    
    uint64_t current_max = max_latency_ns_.load();
    while (latency_ns > current_max && 
           !max_latency_ns_.compare_exchange_weak(current_max, latency_ns)) {
        // Retry if another thread updated max_latency_ns_
    }
}

void OrderbookMetrics::RecordTradeGenerated()
{
    trades_generated_.fetch_add(1);
}

void OrderbookMetrics::RecordOrderCancelled()
{
    orders_cancelled_.fetch_add(1);
}

void OrderbookMetrics::RecordOrderModified()
{
    orders_modified_.fetch_add(1);
}

void OrderbookMetrics::RecordInvalidOrder()
{
    invalid_orders_.fetch_add(1);
}

void OrderbookMetrics::RecordRejectedOrder()
{
    rejected_orders_.fetch_add(1);
}

void OrderbookMetrics::UpdateOrderCount(size_t current_count)
{
    current_order_count_.store(current_count);
    
    // Update peak count
    size_t current_peak = peak_order_count_.load();
    while (current_count > current_peak && 
           !peak_order_count_.compare_exchange_weak(current_peak, current_count)) {
        // Retry if another thread updated peak_order_count_
    }
}

double OrderbookMetrics::GetAverageLatency() const
{
    uint64_t total_orders = orders_processed_.load();
    if (total_orders == 0) {
        return 0.0;
    }
    
    uint64_t total_latency = total_latency_ns_.load();
    return static_cast<double>(total_latency) / total_orders;
}

void OrderbookMetrics::UpdateRates()
{
    auto now = std::chrono::steady_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(now - last_reset_time_).count();
    
    if (elapsed >= 1) {
        // Calculate rates per second
        uint64_t orders_processed = orders_processed_.load();
        uint64_t trades_generated = trades_generated_.load();
        
        orders_per_second_.store(orders_processed / elapsed);
        trades_per_second_.store(trades_generated / elapsed);
        
        last_reset_time_ = now;
    }
}

void OrderbookMetrics::Reset()
{
    orders_processed_.store(0);
    trades_generated_.store(0);
    orders_cancelled_.store(0);
    orders_modified_.store(0);
    invalid_orders_.store(0);
    rejected_orders_.store(0);
    
    total_latency_ns_.store(0);
    min_latency_ns_.store(std::numeric_limits<uint64_t>::max());
    max_latency_ns_.store(0);
    
    orders_per_second_.store(0);
    trades_per_second_.store(0);
    
    last_reset_time_ = std::chrono::steady_clock::now();
}

std::string OrderbookMetrics::GetMetricsReport() const
{
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(2);
    
    oss << "=== Orderbook Metrics Report ===\n";
    oss << "Performance:\n";
    oss << "  Total Orders Processed: " << GetTotalOrdersProcessed() << "\n";
    oss << "  Total Trades Generated: " << GetTotalTradesGenerated() << "\n";
    oss << "  Total Orders Cancelled: " << GetTotalOrdersCancelled() << "\n";
    oss << "  Total Orders Modified: " << GetTotalOrdersModified() << "\n";
    
    oss << "\nLatency (nanoseconds):\n";
    oss << "  Average: " << GetAverageLatency() << "\n";
    oss << "  Minimum: " << GetMinLatency() << "\n";
    oss << "  Maximum: " << GetMaxLatency() << "\n";
    
    oss << "\nThroughput:\n";
    oss << "  Orders/Second: " << GetOrdersPerSecond() << "\n";
    oss << "  Trades/Second: " << GetTradesPerSecond() << "\n";
    
    oss << "\nErrors:\n";
    oss << "  Invalid Orders: " << GetInvalidOrders() << "\n";
    oss << "  Rejected Orders: " << GetRejectedOrders() << "\n";
    
    oss << "\nMemory:\n";
    oss << "  Current Orders: " << GetCurrentOrderCount() << "\n";
    oss << "  Peak Orders: " << GetPeakOrderCount() << "\n";
    
    return oss.str();
} 