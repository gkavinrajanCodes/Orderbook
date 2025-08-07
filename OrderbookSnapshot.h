#pragma once

#include <vector>
#include <string>
#include <fstream>
#include <chrono>
#include "Order.h"
#include "Trade.h"
#include "Usings.h"

struct SnapshotData {
    struct OrderData {
        OrderId orderId;
        OrderType orderType;
        Side side;
        Price price;
        Quantity initialQuantity;
        Quantity remainingQuantity;
        std::chrono::system_clock::time_point timestamp;
    };
    
    struct TradeData {
        OrderId bidOrderId;
        Price bidPrice;
        Quantity bidQuantity;
        OrderId askOrderId;
        Price askPrice;
        Quantity askQuantity;
        std::chrono::system_clock::time_point timestamp;
    };
    
    std::vector<OrderData> orders;
    std::vector<TradeData> trades;
    std::chrono::system_clock::time_point snapshotTimestamp;
    uint64_t version{1};
};

class OrderbookSnapshot {
private:
    std::string snapshot_dir_{"./snapshots"};
    std::string snapshot_prefix_{"orderbook_snapshot"};
    
public:
    OrderbookSnapshot() = default;
    explicit OrderbookSnapshot(const std::string& dir) : snapshot_dir_(dir) {}
    
    // Save orderbook state to file
    bool SaveSnapshot(const std::string& filename, const SnapshotData& data);
    
    // Load orderbook state from file
    bool LoadSnapshot(const std::string& filename, SnapshotData& data);
    
    // Generate filename with timestamp
    std::string GenerateSnapshotFilename() const;
    
    // List available snapshots
    std::vector<std::string> ListSnapshots() const;
    
    // Get latest snapshot
    std::string GetLatestSnapshot() const;
    
    // Cleanup old snapshots
    void CleanupOldSnapshots(size_t keep_count = 10);
    
    // Configuration
    void SetSnapshotDirectory(const std::string& dir) { snapshot_dir_ = dir; }
    void SetSnapshotPrefix(const std::string& prefix) { snapshot_prefix_ = prefix; }
}; 