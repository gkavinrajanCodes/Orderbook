#pragma once

#include "Order.h"
#include <memory>
#include <chrono>

// Extended order types for advanced trading strategies
enum class AdvancedOrderType {
    GoodTillCancel,
    FillAndKill,
    FillOrKill,
    GoodForDay,
    Market,
    StopLoss,        // Triggers when price hits stop level
    StopLimit,       // Stop order with limit price
    Iceberg,         // Large order split into smaller visible orders
    TWAP,           // Time-Weighted Average Price
    VWAP,           // Volume-Weighted Average Price
    TrailingStop,   // Stop order that trails the price
    BracketOrder    // OCO (One-Cancels-Other) order
};

class AdvancedOrder : public Order {
private:
    AdvancedOrderType advancedType_;
    Price stopPrice_{0};
    Price limitPrice_{0};
    Quantity visibleQuantity_{0};  // For iceberg orders
    std::chrono::milliseconds timeSlice_{0};  // For TWAP/VWAP
    std::chrono::system_clock::time_point startTime_;
    std::chrono::system_clock::time_point endTime_;
    Price trailingStopPrice_{0};
    OrderId parentOrderId_{0};  // For bracket orders

public:
    AdvancedOrder(AdvancedOrderType type, OrderId orderId, Side side, 
                  Price price, Quantity quantity)
        : Order(static_cast<OrderType>(type), orderId, side, price, quantity)
        , advancedType_(type)
        , visibleQuantity_(quantity)
        , startTime_(std::chrono::system_clock::now())
    {
    }
    
    // Getters
    AdvancedOrderType GetAdvancedType() const { return advancedType_; }
    Price GetStopPrice() const { return stopPrice_; }
    Price GetLimitPrice() const { return limitPrice_; }
    Quantity GetVisibleQuantity() const { return visibleQuantity_; }
    std::chrono::milliseconds GetTimeSlice() const { return timeSlice_; }
    Price GetTrailingStopPrice() const { return trailingStopPrice_; }
    OrderId GetParentOrderId() const { return parentOrderId_; }
    
    // Setters
    void SetStopPrice(Price price) { stopPrice_ = price; }
    void SetLimitPrice(Price price) { limitPrice_ = price; }
    void SetVisibleQuantity(Quantity qty) { visibleQuantity_ = qty; }
    void SetTimeSlice(std::chrono::milliseconds slice) { timeSlice_ = slice; }
    void SetTrailingStopPrice(Price price) { trailingStopPrice_ = price; }
    void SetParentOrderId(OrderId id) { parentOrderId_ = id; }
    void SetEndTime(std::chrono::system_clock::time_point end) { endTime_ = end; }
    
    // Advanced order logic
    bool ShouldTriggerStopLoss(Price currentPrice) const;
    bool ShouldTriggerStopLimit(Price currentPrice) const;
    bool ShouldUpdateTrailingStop(Price currentPrice) const;
    bool IsTimeSliceExpired() const;
    bool IsIcebergOrder() const { return advancedType_ == AdvancedOrderType::Iceberg; }
    bool IsTWAPOrder() const { return advancedType_ == AdvancedOrderType::TWAP; }
    bool IsVWAPOrder() const { return advancedType_ == AdvancedOrderType::VWAP; }
    bool IsStopLossOrder() const { return advancedType_ == AdvancedOrderType::StopLoss; }
    bool IsStopLimitOrder() const { return advancedType_ == AdvancedOrderType::StopLimit; }
    bool IsTrailingStopOrder() const { return advancedType_ == AdvancedOrderType::TrailingStop; }
};

using AdvancedOrderPointer = std::shared_ptr<AdvancedOrder>;

// Factory functions for creating advanced orders
AdvancedOrderPointer CreateStopLossOrder(OrderId orderId, Side side, Price stopPrice, 
                                        Price limitPrice, Quantity quantity);

AdvancedOrderPointer CreateStopLimitOrder(OrderId orderId, Side side, Price stopPrice, 
                                         Price limitPrice, Quantity quantity);

AdvancedOrderPointer CreateIcebergOrder(OrderId orderId, Side side, Price price, 
                                       Quantity totalQuantity, Quantity visibleQuantity);

AdvancedOrderPointer CreateTWAPOrder(OrderId orderId, Side side, Price price, 
                                    Quantity quantity, std::chrono::milliseconds timeSlice);

AdvancedOrderPointer CreateVWAPOrder(OrderId orderId, Side side, Price price, 
                                    Quantity quantity, std::chrono::milliseconds timeSlice);

AdvancedOrderPointer CreateTrailingStopOrder(OrderId orderId, Side side, Price trailingPrice, 
                                            Quantity quantity); 