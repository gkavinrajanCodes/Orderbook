#include "OrderbookThread.h"
#include "BinanceFeed.h"
#include <iostream>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ssl/context.hpp>

using namespace hft;

int main() {
    std::cout << "[Main] Starting Phase 1: Binance WebSocket Clone...\n";

    // 1. Initialize our high-performance matching engine thread
    OrderbookThread engine(-1); 
    engine.Start();

    // 2. Start Data Recorder (Phase 2)
    std::string symbol = "btcusdt";
    DataRecorder recorder(symbol);
    recorder.Start();

    // 3. Setup Boost.Asio context for networking
    boost::asio::io_context ioc;
    boost::asio::ssl::context ctx{boost::asio::ssl::context::tlsv12_client};
    ctx.set_default_verify_paths();

    // 4. Start Binance Feed
    BinanceFeed feed(ioc, ctx, engine.GetInputQueue(), recorder);
    
    std::cout << "[Main] Connecting to wss://stream.binance.com:9443/ws/" << symbol << "@depth\n";
    feed.Run("stream.binance.com", "9443", symbol);

    // 5. Run the IO context (this blocks while connected)
    ioc.run();

    engine.Stop();
    recorder.Stop();
    return 0;
}
