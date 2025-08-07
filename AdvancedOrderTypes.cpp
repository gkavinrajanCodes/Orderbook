#include "AdvancedOrderTypes.h"
#include <algorithm>

bool AdvancedOrder::ShouldTriggerStopLoss(Price currentPrice) const
{
    if (advancedType_ != AdvancedOrderType::StopLoss) {
        return false;
    }
    
    if (GetSide() == Side::Buy) {
        // Buy stop loss triggers when price falls below stop price
        return currentPrice <= stopPrice_;
    } else {
        // Sell stop loss triggers when price rises above stop price
        return currentPrice >= stopPrice_;
    }
}

bool AdvancedOrder::ShouldTriggerStopLimit(Price currentPrice) const
{
    if (advancedType_ != AdvancedOrderType::StopLimit) {
        return false;
    }
    
    // First check if stop condition is met
    if (!ShouldTriggerStopLoss(currentPrice)) {
        return false;
    }
    
    // Then check if limit condition is met
    if (GetSide() == Side::Buy) {
        // Buy stop limit: price should be at or below limit price
        return currentPrice <= limitPrice_;
    } else {
        // Sell stop limit: price should be at or above limit price
        return currentPrice >= limitPrice_;
    }
}

bool AdvancedOrder::ShouldUpdateTrailingStop(Price currentPrice) const
{
    if (advancedType_ != AdvancedOrderType::TrailingStop) {
        return false;
    }
    
    if (GetSide() == Side::Buy) {
        // For buy orders, trailing stop follows price down
        if (currentPrice < trailingStopPrice_) {
            return true;
        }
    } else {
        // For sell orders, trailing stop follows price up
        if (currentPrice > trailingStopPrice_) {
            return true;
        }
    }
    
    return false;
}

bool AdvancedOrder::IsTimeSliceExpired() const
{
    if (advancedType_ != AdvancedOrderType::TWAP && advancedType_ != AdvancedOrderType::VWAP) {
        return false;
    }
    
    auto now = std::chrono::system_clock::now();
    auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - startTime_);
    
    return elapsed >= timeSlice_;
}

// Factory functions for creating advanced orders
AdvancedOrderPointer CreateStopLossOrder(OrderId orderId, Side side, Price stopPrice, 
                                        Price limitPrice, Quantity quantity)
{
    auto order = std::make_shared<AdvancedOrder>(AdvancedOrderType::StopLoss, orderId, side, limitPrice, quantity);
    order->SetStopPrice(stopPrice);
    return order;
}

AdvancedOrderPointer CreateStopLimitOrder(OrderId orderId, Side side, Price stopPrice, 
                                         Price limitPrice, Quantity quantity)
{
    auto order = std::make_shared<AdvancedOrder>(AdvancedOrderType::StopLimit, orderId, side, limitPrice, quantity);
    order->SetStopPrice(stopPrice);
    order->SetLimitPrice(limitPrice);
    return order;
}

AdvancedOrderPointer CreateIcebergOrder(OrderId orderId, Side side, Price price, 
                                       Quantity totalQuantity, Quantity visibleQuantity)
{
    auto order = std::make_shared<AdvancedOrder>(AdvancedOrderType::Iceberg, orderId, side, price, totalQuantity);
    order->SetVisibleQuantity(visibleQuantity);
    return order;
}

AdvancedOrderPointer CreateTWAPOrder(OrderId orderId, Side side, Price price, 
                                    Quantity quantity, std::chrono::milliseconds timeSlice)
{
    auto order = std::make_shared<AdvancedOrder>(AdvancedOrderType::TWAP, orderId, side, price, quantity);
    order->SetTimeSlice(timeSlice);
    return order;
}

AdvancedOrderPointer CreateVWAPOrder(OrderId orderId, Side side, Price price, 
                                    Quantity quantity, std::chrono::milliseconds timeSlice)
{
    auto order = std::make_shared<AdvancedOrder>(AdvancedOrderType::VWAP, orderId, side, price, quantity);
    order->SetTimeSlice(timeSlice);
    return order;
}

AdvancedOrderPointer CreateTrailingStopOrder(OrderId orderId, Side side, Price trailingPrice, 
                                            Quantity quantity)
{
    auto order = std::make_shared<AdvancedOrder>(AdvancedOrderType::TrailingStop, orderId, side, trailingPrice, quantity);
    order->SetTrailingStopPrice(trailingPrice);
    return order;
} 