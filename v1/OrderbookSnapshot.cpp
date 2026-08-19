 
#include <filesystem>
#include <sstream>
#include <algorithm>
#include <iomanip>

namespace fs = std::filesystem;

bool OrderbookSnapshot::SaveSnapshot(const std::string& filename, const SnapshotData& data)
{
    try {
        // Create directory if it doesn't exist
        fs::create_directories(snapshot_dir_);
        
        std::string full_path = (fs::path(snapshot_dir_) / filename).string();
        std::ofstream file(full_path, std::ios::binary);
        
        if (!file.is_open()) {
            return false;
        }
        
        // Write version
        file.write(reinterpret_cast<const char*>(&data.version), sizeof(data.version));
        
        // Write timestamp
        auto timestamp = std::chrono::duration_cast<std::chrono::milliseconds>(
            data.snapshotTimestamp.time_since_epoch()).count();
        file.write(reinterpret_cast<const char*>(&timestamp), sizeof(timestamp));
        
        // Write orders
        size_t order_count = data.orders.size();
        file.write(reinterpret_cast<const char*>(&order_count), sizeof(order_count));
        
        for (const auto& order : data.orders) {
            file.write(reinterpret_cast<const char*>(&order.orderId), sizeof(order.orderId));
            file.write(reinterpret_cast<const char*>(&order.orderType), sizeof(order.orderType));
            file.write(reinterpret_cast<const char*>(&order.side), sizeof(order.side));
            file.write(reinterpret_cast<const char*>(&order.price), sizeof(order.price));
            file.write(reinterpret_cast<const char*>(&order.initialQuantity), sizeof(order.initialQuantity));
            file.write(reinterpret_cast<const char*>(&order.remainingQuantity), sizeof(order.remainingQuantity));
            
            auto order_timestamp = std::chrono::duration_cast<std::chrono::milliseconds>(
                order.timestamp.time_since_epoch()).count();
            file.write(reinterpret_cast<const char*>(&order_timestamp), sizeof(order_timestamp));
        }
        
        // Write trades
        size_t trade_count = data.trades.size();
        file.write(reinterpret_cast<const char*>(&trade_count), sizeof(trade_count));
        
        for (const auto& trade : data.trades) {
            file.write(reinterpret_cast<const char*>(&trade.bidOrderId), sizeof(trade.bidOrderId));
            file.write(reinterpret_cast<const char*>(&trade.bidPrice), sizeof(trade.bidPrice));
            file.write(reinterpret_cast<const char*>(&trade.bidQuantity), sizeof(trade.bidQuantity));
            file.write(reinterpret_cast<const char*>(&trade.askOrderId), sizeof(trade.askOrderId));
            file.write(reinterpret_cast<const char*>(&trade.askPrice), sizeof(trade.askPrice));
            file.write(reinterpret_cast<const char*>(&trade.askQuantity), sizeof(trade.askQuantity));
            
            auto trade_timestamp = std::chrono::duration_cast<std::chrono::milliseconds>(
                trade.timestamp.time_since_epoch()).count();
            file.write(reinterpret_cast<const char*>(&trade_timestamp), sizeof(trade_timestamp));
        }
        
        return true;
    }
    catch (const std::exception&) {
        return false;
    }
}

bool OrderbookSnapshot::LoadSnapshot(const std::string& filename, SnapshotData& data)
{
    try {
        std::string full_path = (fs::path(snapshot_dir_) / filename).string();
        std::ifstream file(full_path, std::ios::binary);
        
        if (!file.is_open()) {
            return false;
        }
        
        // Read version
        file.read(reinterpret_cast<char*>(&data.version), sizeof(data.version));
        
        // Read timestamp
        int64_t timestamp;
        file.read(reinterpret_cast<char*>(&timestamp), sizeof(timestamp));
        data.snapshotTimestamp = std::chrono::system_clock::time_point(
            std::chrono::milliseconds(timestamp));
        
        // Read orders
        size_t order_count;
        file.read(reinterpret_cast<char*>(&order_count), sizeof(order_count));
        data.orders.resize(order_count);
        
        for (auto& order : data.orders) {
            file.read(reinterpret_cast<char*>(&order.orderId), sizeof(order.orderId));
            file.read(reinterpret_cast<char*>(&order.orderType), sizeof(order.orderType));
            file.read(reinterpret_cast<char*>(&order.side), sizeof(order.side));
            file.read(reinterpret_cast<char*>(&order.price), sizeof(order.price));
            file.read(reinterpret_cast<char*>(&order.initialQuantity), sizeof(order.initialQuantity));
            file.read(reinterpret_cast<char*>(&order.remainingQuantity), sizeof(order.remainingQuantity));
            
            int64_t order_timestamp;
            file.read(reinterpret_cast<char*>(&order_timestamp), sizeof(order_timestamp));
            order.timestamp = std::chrono::system_clock::time_point(
                std::chrono::milliseconds(order_timestamp));
        }
        
        // Read trades
        size_t trade_count;
        file.read(reinterpret_cast<char*>(&trade_count), sizeof(trade_count));
        data.trades.resize(trade_count);
        
        for (auto& trade : data.trades) {
            file.read(reinterpret_cast<char*>(&trade.bidOrderId), sizeof(trade.bidOrderId));
            file.read(reinterpret_cast<char*>(&trade.bidPrice), sizeof(trade.bidPrice));
            file.read(reinterpret_cast<char*>(&trade.bidQuantity), sizeof(trade.bidQuantity));
            file.read(reinterpret_cast<char*>(&trade.askOrderId), sizeof(trade.askOrderId));
            file.read(reinterpret_cast<char*>(&trade.askPrice), sizeof(trade.askPrice));
            file.read(reinterpret_cast<char*>(&trade.askQuantity), sizeof(trade.askQuantity));
            
            int64_t trade_timestamp;
            file.read(reinterpret_cast<char*>(&trade_timestamp), sizeof(trade_timestamp));
            trade.timestamp = std::chrono::system_clock::time_point(
                std::chrono::milliseconds(trade_timestamp));
        }
        
        return true;
    }
    catch (const std::exception&) {
        return false;
    }
}

std::string OrderbookSnapshot::GenerateSnapshotFilename() const
{
    auto now = std::chrono::system_clock::now();
    auto timestamp = std::chrono::duration_cast<std::chrono::milliseconds>(
        now.time_since_epoch()).count();
    
    std::ostringstream oss;
    oss << snapshot_prefix_ << "_" << timestamp << ".snap";
    return oss.str();
}

std::vector<std::string> OrderbookSnapshot::ListSnapshots() const
{
    std::vector<std::string> snapshots;
    
    try {
        if (!fs::exists(snapshot_dir_)) {
            return snapshots;
        }
        
        for (const auto& entry : fs::directory_iterator(snapshot_dir_)) {
            if (entry.is_regular_file() && entry.path().extension() == ".snap") {
                snapshots.push_back(entry.path().filename().string());
            }
        }
        
        // Sort by filename (which includes timestamp)
        std::sort(snapshots.begin(), snapshots.end());
    }
    catch (const std::exception&) {
        // Return empty vector on error
    }
    
    return snapshots;
}

std::string OrderbookSnapshot::GetLatestSnapshot() const
{
    auto snapshots = ListSnapshots();
    if (snapshots.empty()) {
        return "";
    }
    return snapshots.back();
}

void OrderbookSnapshot::CleanupOldSnapshots(size_t keep_count)
{
    auto snapshots = ListSnapshots();
    
    if (snapshots.size() <= keep_count) {
        return;
    }
    
    // Remove oldest snapshots
    size_t to_remove = snapshots.size() - keep_count;
    
    for (size_t i = 0; i < to_remove; ++i) {
        std::string file_path = (fs::path(snapshot_dir_) / snapshots[i]).string();
        try {
            fs::remove(file_path);
        }
        catch (const std::exception&) {
            // Ignore errors during cleanup
        }
    }
}