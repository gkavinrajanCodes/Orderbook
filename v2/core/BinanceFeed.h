#pragma once

#include "OrderbookThread.h"
#include "DataRecorder.h"
#include <boost/asio/io_context.hpp>
#include <boost/asio/ssl/context.hpp>
#include <string>
#include <memory>

namespace hft {

class BinanceFeed {
public:
    BinanceFeed(boost::asio::io_context& ioc, boost::asio::ssl::context& ctx, OrderbookThread::InQueue& in_queue, DataRecorder& recorder);
    ~BinanceFeed();

    // Start connection to wss://stream.binance.com:9443/ws/<symbol>@depth
    void Run(const std::string& host, const std::string& port, const std::string& symbol);

private:
    class Impl;
    std::shared_ptr<Impl> impl_;
};

} // namespace hft
