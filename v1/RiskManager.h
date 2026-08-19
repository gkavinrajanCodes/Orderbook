#pragma once

#include <unordered_map>
#include <memory>
#include <limits>
#include "Usings.h"
#include "Order.h"

using Symbol = std::string;
using ClientId = std::string;

struct PositionLimits {
    int64_t max_long_position_{std::numeric_limits<int64_t>::max()};
    int64_t max_short_position_{std::numeric_limits<int64_t>::max()};
    uint32_t max_order_size_{std::numeric_limits<uint32_t>::max()};
    Price min_price_{0};
    Price max_price_{std::numeric_limits<Price>::max()};
};

class RiskManager {
private:
    // Position tracking per client and symbol
    std::unordered_map<ClientId, std::unordered_map<Symbol, int64_t>> positions_;
    
    // Risk limits per client
    std::unordered_map<ClientId, PositionLimits> client_limits_;
    
    // Global limits
    PositionLimits global_limits_;
    
    // Statistics
    std::atomic<uint64_t> orders_rejected_{0};
    std::atomic<uint64_t> orders_accepted_{0};

public:
    RiskManager() = default;
    
    // Risk validation
    bool ValidateOrder(const Order& order, const ClientId& clientId, const Symbol& symbol);
    
    // Position management
    void UpdatePosition(const ClientId& clientId, const Symbol& symbol, 
                       Side side, Quantity quantity);
    int64_t GetPosition(const ClientId& clientId, const Symbol& symbol) const;
    
    // Limit management
    void SetClientLimits(const ClientId& clientId, const PositionLimits& limits);
    void SetGlobalLimits(const PositionLimits& limits);
    
    // Statistics
    uint64_t GetRejectedOrders() const { return orders_rejected_.load(); }
    uint64_t GetAcceptedOrders() const { return orders_accepted_.load(); }
    
    // Utility
    bool WouldExceedPositionLimit(const Order& order, const ClientId& clientId, 
                                 const Symbol& symbol) const;
    bool IsOrderSizeValid(const Order& order, const ClientId& clientId) const;
    bool IsPriceValid(const Order& order, const ClientId& clientId) const;
}; 