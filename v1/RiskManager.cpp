#include "RiskManager.h"
#include <stdexcept>

bool RiskManager::ValidateOrder(const Order& order, const ClientId& clientId, const Symbol& symbol)
{
    // Check position limits
    if (WouldExceedPositionLimit(order, clientId, symbol)) {
        orders_rejected_.fetch_add(1);
        return false;
    }
    
    // Check order size limits
    if (!IsOrderSizeValid(order, clientId)) {
        orders_rejected_.fetch_add(1);
        return false;
    }
    
    // Check price limits
    if (!IsPriceValid(order, clientId)) {
        orders_rejected_.fetch_add(1);
        return false;
    }
    
    orders_accepted_.fetch_add(1);
    return true;
}

void RiskManager::UpdatePosition(const ClientId& clientId, const Symbol& symbol, 
                                Side side, Quantity quantity)
{
    auto& client_positions = positions_[clientId];
    auto& position = client_positions[symbol];
    
    if (side == Side::Buy) {
        position += static_cast<int64_t>(quantity);
    } else {
        position -= static_cast<int64_t>(quantity);
    }
}

int64_t RiskManager::GetPosition(const ClientId& clientId, const Symbol& symbol) const
{
    auto client_it = positions_.find(clientId);
    if (client_it == positions_.end()) {
        return 0;
    }
    
    auto symbol_it = client_it->second.find(symbol);
    if (symbol_it == client_it->second.end()) {
        return 0;
    }
    
    return symbol_it->second;
}

void RiskManager::SetClientLimits(const ClientId& clientId, const PositionLimits& limits)
{
    client_limits_[clientId] = limits;
}

void RiskManager::SetGlobalLimits(const PositionLimits& limits)
{
    global_limits_ = limits;
}

bool RiskManager::WouldExceedPositionLimit(const Order& order, const ClientId& clientId, 
                                          const Symbol& symbol) const
{
    // Get current position
    int64_t current_position = GetPosition(clientId, symbol);
    
    // Calculate what position would be after this order
    int64_t position_change = (order.GetSide() == Side::Buy) ? 
        static_cast<int64_t>(order.GetInitialQuantity()) : 
        -static_cast<int64_t>(order.GetInitialQuantity());
    
    int64_t new_position = current_position + position_change;
    
    // Get limits (client-specific or global)
    PositionLimits limits = global_limits_;
    auto client_it = client_limits_.find(clientId);
    if (client_it != client_limits_.end()) {
        limits = client_it->second;
    }
    
    // Check limits
    if (new_position > limits.max_long_position_) {
        return true;
    }
    
    if (new_position < -limits.max_short_position_) {
        return true;
    }
    
    return false;
}

bool RiskManager::IsOrderSizeValid(const Order& order, const ClientId& clientId) const
{
    // Get limits
    PositionLimits limits = global_limits_;
    auto client_it = client_limits_.find(clientId);
    if (client_it != client_limits_.end()) {
        limits = client_it->second;
    }
    
    return order.GetInitialQuantity() <= limits.max_order_size_;
}

bool RiskManager::IsPriceValid(const Order& order, const ClientId& clientId) const
{
    // Market orders don't have a price to validate
    if (order.GetOrderType() == OrderType::Market) {
        return true;
    }
    
    // Get limits
    PositionLimits limits = global_limits_;
    auto client_it = client_limits_.find(clientId);
    if (client_it != client_limits_.end()) {
        limits = client_it->second;
    }
    
    Price order_price = order.GetPrice();
    return order_price >= limits.min_price_ && order_price <= limits.max_price_;
} 