#include "MultiInstrumentOrderbook.h"
#include <algorithm>
#include <stdexcept>

Trades MultiInstrumentOrderbook::AddOrder(const Symbol& symbol, OrderPointer order)
{
    // Acquire write lock for symbol management
    std::unique_lock write_lock(rw_mutex_);
    
    // Find or create orderbook for this symbol
    auto it = orderbooks_.find(symbol);
    if (it == orderbooks_.end()) {
        // Check if we can add a new symbol
        if (orderbooks_.size() >= max_symbols_) {
            throw std::runtime_error("Maximum number of symbols reached");
        }
        
        // Create new orderbook for this symbol
        auto [new_it, inserted] = orderbooks_.emplace(symbol, std::make_unique<Orderbook>());
        if (!inserted) {
            throw std::runtime_error("Failed to create orderbook for symbol: " + symbol);
        }
        it = new_it;
    }
    
    // Check order count limit
    if (it->second->Size() >= max_orders_per_symbol_) {
        throw std::runtime_error("Maximum orders reached for symbol: " + symbol);
    }
    
    // Release write lock before order processing
    write_lock.unlock();
    
    // Process the order
    Trades trades = it->second->AddOrder(order);
    
    // Update statistics
    total_orders_processed_.fetch_add(1);
    total_trades_generated_.fetch_add(trades.size());
    
    return trades;
}

void MultiInstrumentOrderbook::CancelOrder(const Symbol& symbol, OrderId orderId)
{
    std::shared_lock read_lock(rw_mutex_);
    
    auto it = orderbooks_.find(symbol);
    if (it == orderbooks_.end()) {
        throw std::runtime_error("Symbol not found: " + symbol);
    }
    
    it->second->CancelOrder(orderId);
}

Trades MultiInstrumentOrderbook::ModifyOrder(const Symbol& symbol, OrderModify order)
{
    std::shared_lock read_lock(rw_mutex_);
    
    auto it = orderbooks_.find(symbol);
    if (it == orderbooks_.end()) {
        throw std::runtime_error("Symbol not found: " + symbol);
    }
    
    Trades trades = it->second->ModifyOrder(order);
    total_trades_generated_.fetch_add(trades.size());
    
    return trades;
}

std::size_t MultiInstrumentOrderbook::GetSymbolOrderCount(const Symbol& symbol) const
{
    std::shared_lock read_lock(rw_mutex_);
    
    auto it = orderbooks_.find(symbol);
    if (it == orderbooks_.end()) {
        return 0;
    }
    
    return it->second->Size();
}

OrderbookLevelInfos MultiInstrumentOrderbook::GetOrderInfos(const Symbol& symbol) const
{
    std::shared_lock read_lock(rw_mutex_);
    
    auto it = orderbooks_.find(symbol);
    if (it == orderbooks_.end()) {
        return OrderbookLevelInfos{{}, {}}; // Empty orderbook
    }
    
    return it->second->GetOrderInfos();
}

std::vector<Symbol> MultiInstrumentOrderbook::GetAllSymbols() const
{
    std::shared_lock read_lock(rw_mutex_);
    
    std::vector<Symbol> symbols;
    symbols.reserve(orderbooks_.size());
    
    for (const auto& [symbol, _] : orderbooks_) {
        symbols.push_back(symbol);
    }
    
    return symbols;
}

void MultiInstrumentOrderbook::RemoveSymbol(const Symbol& symbol)
{
    std::unique_lock write_lock(rw_mutex_);
    orderbooks_.erase(symbol);
}

void MultiInstrumentOrderbook::ClearAllSymbols()
{
    std::unique_lock write_lock(rw_mutex_);
    orderbooks_.clear();
}