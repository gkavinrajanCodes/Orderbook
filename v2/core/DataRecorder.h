#pragma once

#include "Tick.h"
#include "SPSCQueue.h"
#include <atomic>
#include <thread>
#include <string>
#include <memory>

namespace hft {

class DataRecorder {
public:
    // 1M slots = ~17MB queue size, enough to absorb any insane market bursts
    using TickQueue = SPSCQueue<Tick, 1u << 20>; 

    DataRecorder(const std::string& symbol);
    ~DataRecorder();

    void Start();
    void Stop();

    TickQueue& GetQueue() { return *queue_; }

private:
    void RunLoop();
    void RotateFileIfNecessary(uint64_t current_ts_ms);

    std::string symbol_;
    std::unique_ptr<TickQueue> queue_;
    std::atomic<bool> running_{false};
    std::thread thread_;

    class ZstdWriter;
    std::unique_ptr<ZstdWriter> writer_;
};

} // namespace hft
