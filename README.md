# High-Frequency Trading Orderbook Implementation

## Overview

A high-performance, thread-safe orderbook implementation in C++ designed for high-frequency trading (HFT) environments. This orderbook manages buy and sell orders, handles order matching, and supports various order types used in financial markets.

## Key Features

### Core Functionality
- **Order Management**: Add, cancel, and modify orders with full thread safety
- **Order Matching**: Automatic matching of buy and sell orders at compatible prices
- **Multiple Order Types**: Support for GTC, FAK, FOK, GFD, and Market orders
- **Real-time Updates**: Immediate orderbook updates and trade generation
- **Level Data Tracking**: Maintains aggregated quantity and count data per price level

### Supported Order Types
- **Good Till Cancel (GTC)**: Orders remain active until explicitly cancelled
- **Fill and Kill (FAK)**: Orders that must be filled immediately or cancelled
- **Fill or Kill (FOK)**: Orders that must be fully filled immediately or cancelled
- **Good For Day (GFD)**: Orders that expire at the end of the trading day (4 PM)
- **Market Orders**: Orders that execute at the best available price

## Architecture

### Data Structures
- `bids_`: Map of buy orders sorted by price (highest first)
- `asks_`: Map of sell orders sorted by price (lowest first)
- `orders_`: Hash map for O(1) order lookup by ID
- `data_`: Level data tracking quantity and count per price

### Thread Safety
- Full mutex-based thread safety for all operations
- Background thread for automatic GFD order cleanup
- Atomic shutdown mechanism for clean termination

## Usage

### Basic Usage
```cpp
#include "Orderbook.h"

int main() {
    Orderbook orderbook;
    
    // Add a buy order
    auto buyOrder = std::make_shared<Order>(
        OrderType::GoodTillCancel, 1, Side::Buy, 10000, 100
    );
    Trades trades = orderbook.AddOrder(buyOrder);
    
    // Add a sell order that matches
    auto sellOrder = std::make_shared<Order>(
        OrderType::GoodTillCancel, 2, Side::Sell, 10000, 50
    );
    trades = orderbook.AddOrder(sellOrder);
    
    return 0;
}
```

### HFT Integration
```cpp
// Process incoming market data
void ProcessMarketData(const MarketData& data) {
    switch(data.type) {
        case MarketDataType::NewOrder:
            orderbook.AddOrder(CreateOrder(data));
            break;
        case MarketDataType::CancelOrder:
            orderbook.CancelOrder(data.orderId);
            break;
        case MarketDataType::ModifyOrder:
            orderbook.ModifyOrder(CreateOrderModify(data));
            break;
    }
}
```

## Performance Characteristics

### Time Complexity
- **Order Addition**: O(log n) for price level insertion
- **Order Cancellation**: O(1) average case
- **Order Matching**: O(k) where k is number of matching orders
- **Orderbook Query**: O(1) for size, O(n) for level info

### Latency Considerations
- **Single-threaded**: Sub-microsecond order processing
- **Multi-threaded**: Microsecond-level with mutex overhead
- **Network I/O**: Dominates latency in real HFT systems

## HFT Deployment

### Hardware Requirements
- **CPU**: High-frequency processors (3.5+ GHz)
- **Memory**: Low-latency DDR4/DDR5 RAM
- **Network**: 10Gbps+ Ethernet with kernel bypass
- **Storage**: NVMe SSDs for logging

### OS Tuning
```bash
# Disable CPU power management
echo performance | sudo tee /sys/devices/system/cpu/cpu*/cpufreq/scaling_governor

# Set CPU affinity
taskset -cp 0-3 ./orderbook_process
```

### Risk Management
```cpp
// Position tracking
class PositionManager {
    std::map<Symbol, int64_t> positions_;
public:
    void UpdatePosition(const Trade& trade) {
        auto& position = positions_[trade.GetSymbol()];
        if (trade.GetBidTrade().GetOrderId() == myOrderId) {
            position += trade.GetQuantity();
        } else {
            position -= trade.GetQuantity();
        }
    }
};
```

## Testing

Comprehensive test cases covering:
- Order matching scenarios
- Different order types
- Order cancellation
- Order modification
- Market order handling

### Running Tests
```bash
msbuild Orderbook.sln
./OrderbookTest.exe
```

## Building

### Prerequisites
- Visual Studio 2019 or later
- C++17 or later
- Google Test (included)

### Build Commands
```bash
msbuild Orderbook.sln /p:Configuration=Release
```

## License

MIT License - see [LICENSE.txt](LICENSE.txt) for details.

## Disclaimer

This software is provided for educational and research purposes. For production use in financial markets, additional testing, validation, and compliance with regulatory requirements is necessary. 