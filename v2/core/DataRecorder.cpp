#include "DataRecorder.h"
#include <zstd.h>
#include <cstdio>
#include <iostream>
#include <iomanip>
#include <sstream>
#include <chrono>
#include <vector>

namespace hft {

class DataRecorder::ZstdWriter {
    FILE* file_ = nullptr;
    ZSTD_CCtx* cctx_ = nullptr;
    std::vector<char> out_buff_;
    ZSTD_outBuffer out_zstd_;

public:
    ZstdWriter(const std::string& filename) {
        file_ = std::fopen(filename.c_str(), "wb");
        if (!file_) {
            std::cerr << "[DataRecorder] Failed to open file for recording: " << filename << "\n";
            return;
        }

        cctx_ = ZSTD_createCCtx();
        ZSTD_CCtx_setParameter(cctx_, ZSTD_c_compressionLevel, 3); // Level 3 is fast enough for zero-latency

        size_t out_size = ZSTD_CStreamOutSize();
        out_buff_.resize(out_size);
        out_zstd_ = { out_buff_.data(), out_size, 0 };
    }

    ~ZstdWriter() {
        if (cctx_ && file_) {
            ZSTD_inBuffer empty_in = { nullptr, 0, 0 };
            size_t remaining;
            do {
                remaining = ZSTD_compressStream2(cctx_, &out_zstd_, &empty_in, ZSTD_e_end);
                std::fwrite(out_buff_.data(), 1, out_zstd_.pos, file_);
                out_zstd_.pos = 0;
            } while (remaining > 0);
            
            ZSTD_freeCCtx(cctx_);
            std::fclose(file_);
        }
    }

    bool IsValid() const { return file_ != nullptr; }

    void Write(const Tick* ticks, size_t count) {
        if (!cctx_) return;
        
        ZSTD_inBuffer in = { ticks, count * sizeof(Tick), 0 };
        
        while (in.pos < in.size) {
            ZSTD_compressStream2(cctx_, &out_zstd_, &in, ZSTD_e_continue);
            if (out_zstd_.pos == out_zstd_.size) {
                std::fwrite(out_buff_.data(), 1, out_zstd_.pos, file_);
                out_zstd_.pos = 0;
            }
        }
    }
};

DataRecorder::DataRecorder(const std::string& symbol)
    : symbol_(symbol)
    , queue_(std::make_unique<TickQueue>())
{
}

DataRecorder::~DataRecorder() {
    Stop();
}

void DataRecorder::Start() {
    if (running_.load(std::memory_order_relaxed)) return;
    running_.store(true, std::memory_order_release);
    
    // Create initial file
    uint64_t now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    RotateFileIfNecessary(now_ms);

    thread_ = std::thread(&DataRecorder::RunLoop, this);
}

void DataRecorder::Stop() {
    running_.store(false, std::memory_order_release);
    if (thread_.joinable()) {
        thread_.join();
    }
}

void DataRecorder::RotateFileIfNecessary(uint64_t current_ts_ms) {
    // Simple daily rotation based on UTC
    std::time_t t = current_ts_ms / 1000;
    std::tm* tm = std::gmtime(&t);
    
    static int current_yday = -1;
    if (tm->tm_yday != current_yday) {
        current_yday = tm->tm_yday;
        
        std::ostringstream oss;
        oss << symbol_ << "_" 
            << std::put_time(tm, "%Y-%m-%d") << ".bin.zst";
            
        std::cout << "[DataRecorder] Rotating log file to: " << oss.str() << "\n";
        writer_ = std::make_unique<ZstdWriter>(oss.str());
    }
}

void DataRecorder::RunLoop() {
    constexpr int BATCH_SIZE = 1024;
    Tick batch[BATCH_SIZE];

    while (running_.load(std::memory_order_acquire)) {
        int count = 0;
        Tick t;
        // Batch popping
        while (count < BATCH_SIZE && queue_->TryPop(t)) {
            batch[count++] = t;
        }

        if (count > 0) {
            RotateFileIfNecessary(batch[0].timestamp_ms);
            if (writer_ && writer_->IsValid()) {
                writer_->Write(batch, count);
            }
        } else {
            // Backoff if queue is empty
#if defined(__x86_64__)
            __asm__ volatile("pause" ::: "memory");
#else
            std::this_thread::yield();
#endif
        }
    }
    
    // Flush remaining on shutdown
    int count = 0;
    Tick t;
    while (queue_->TryPop(t)) {
        batch[count++] = t;
        if (count == BATCH_SIZE) {
            if (writer_ && writer_->IsValid()) writer_->Write(batch, count);
            count = 0;
        }
    }
    if (count > 0 && writer_ && writer_->IsValid()) {
        writer_->Write(batch, count);
    }
}

} // namespace hft
