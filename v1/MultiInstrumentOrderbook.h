#pragma once

#include <unordered_map>
#include <shared_mutex>
#include <memory>
#include <string>
#include "Orderbook.h"
#include "Usings.h"

using Symbol = std::string;

class MultiInstrumentOrderbook {
private:
    std::unordered_map<Symbol, std::unique_ptr<Orderbook>> orderbooks_;
    mutable std::shared_mutex rw_mutex_; // Read-write lock for better concurrency
    
    // Statistics tracking
    std::atomic<uint64_t> total_orders_processed_{0};
    std::atomic<uint64_t> total_trades_generated_{0};
    
    // Configuration
    size_t max_symbols_{1000};
    size_t max_orders_per_symbol_{1000000};

public:
    MultiInstrumentOrderbook() = default;
    
    // Order management
    Trades AddOrder(const Symbol& symbol, OrderPointer order);
    void CancelOrder(const Symbol& symbol, OrderId orderId);
    Trades ModifyOrder(const Symbol& symbol, OrderModify order);
    
    // Query operations
    std::size_t GetSymbolOrderCount(const Symbol& symbol) const;
    OrderbookLevelInfos GetOrderInfos(const Symbol& symbol) const;
    std::vector<Symbol> GetAllSymbols() const;
    
    // Statistics
    uint64_t GetTotalOrdersProcessed() const { return total_orders_processed_.load(); }
    uint64_t GetTotalTradesGenerated() const { return total_trades_generated_.load(); }
    
    // Configuration
    void SetMaxSymbols(size_t max) { max_symbols_ = max; }
    void SetMaxOrdersPerSymbol(size_t max) { max_orders_per_symbol_ = max; }
    
    // Cleanup
    void RemoveSymbol(const Symbol& symbol);
    void ClearAllSymbols();
};