#include "BinanceFeed.h"
#include <boost/beast/core.hpp>
#include <boost/beast/ssl.hpp>
#include <boost/beast/websocket.hpp>
#include <boost/beast/websocket/ssl.hpp>
#include <boost/asio/strand.hpp>
#include <simdjson.h>
#include <iostream>
#include <charconv>

namespace beast = boost::beast;
namespace http = beast::http;
namespace websocket = beast::websocket;
namespace asio = boost::asio;
namespace ssl = boost::asio::ssl;
using tcp = boost::asio::ip::tcp;

namespace hft {

class BinanceFeed::Impl : public std::enable_shared_from_this<Impl> {
    tcp::resolver resolver_;
    websocket::stream<beast::ssl_stream<beast::tcp_stream>> ws_;
    beast::flat_buffer buffer_;
    std::string host_;
    std::string symbol_;
    OrderbookThread::InQueue& in_queue_;
    DataRecorder& recorder_;

    simdjson::ondemand::parser parser_;

    OrderId next_id_ = 1;
    std::unordered_map<Price, OrderId> bid_ids_;
    std::unordered_map<Price, OrderId> ask_ids_;

public:
    Impl(asio::io_context& ioc, ssl::context& ctx, OrderbookThread::InQueue& in_queue, DataRecorder& recorder)
        : resolver_(asio::make_strand(ioc))
        , ws_(asio::make_strand(ioc), ctx)
        , in_queue_(in_queue)
        , recorder_(recorder)
    {
    }

    void Run(std::string host, std::string port, std::string symbol) {
        host_ = host;
        symbol_ = symbol;
        resolver_.async_resolve(host, port,
            beast::bind_front_handler(&Impl::OnResolve, shared_from_this()));
    }

private:
    void OnResolve(beast::error_code ec, tcp::resolver::results_type results) {
        if (ec) { std::cerr << "Resolve error: " << ec.message() << "\n"; return; }
        beast::get_lowest_layer(ws_).async_connect(results,
            beast::bind_front_handler(&Impl::OnConnect, shared_from_this()));
    }

    void OnConnect(beast::error_code ec, tcp::resolver::results_type::endpoint_type ep) {
        if (ec) { std::cerr << "Connect error: " << ec.message() << "\n"; return; }
        
        if(!SSL_set_tlsext_host_name(ws_.next_layer().native_handle(), host_.c_str())) {
            ec = beast::error_code(static_cast<int>(::ERR_get_error()), asio::error::get_ssl_category());
            std::cerr << "SNI error: " << ec.message() << "\n";
            return;
        }

        ws_.next_layer().async_handshake(ssl::stream_base::client,
            beast::bind_front_handler(&Impl::OnSSLHandshake, shared_from_this()));
    }

    void OnSSLHandshake(beast::error_code ec) {
        if (ec) { std::cerr << "SSL Handshake error: " << ec.message() << "\n"; return; }

        std::string path = "/ws/" + symbol_ + "@depth";
        ws_.async_handshake(host_, path,
            beast::bind_front_handler(&Impl::OnHandshake, shared_from_this()));
    }

    void OnHandshake(beast::error_code ec) {
        if (ec) { std::cerr << "WS Handshake error: " << ec.message() << "\n"; return; }
        std::cout << "[BinanceFeed] Connected! Listening for L2 updates...\n";
        DoRead();
    }

    void DoRead() {
        ws_.async_read(buffer_,
            beast::bind_front_handler(&Impl::OnRead, shared_from_this()));
    }

    void OnRead(beast::error_code ec, std::size_t bytes_transferred) {
        boost::ignore_unused(bytes_transferred);
        if (ec) { std::cerr << "Read error: " << ec.message() << "\n"; return; }

        ProcessMessage(beast::buffers_to_string(buffer_.data()));
        buffer_.consume(buffer_.size());
        DoRead();
    }

    Price ParsePrice(std::string_view s) {
        double d = 0;
        auto result = std::from_chars(s.data(), s.data() + s.size(), d);
        if (result.ec != std::errc()) {
            return 0; // Error fallback
        }
        return static_cast<Price>(d * 100); 
    }

    Quantity ParseQty(std::string_view s) {
        double d = 0;
        auto result = std::from_chars(s.data(), s.data() + s.size(), d);
        if (result.ec != std::errc()) {
            return 0; 
        }
        return static_cast<Quantity>(d * 1000); 
    }

    void ProcessMessage(const std::string& json_str) {
        try {
            simdjson::padded_string json(json_str);
            auto doc = parser_.iterate(json);
            
            std::string_view e_type = doc["e"].get_string();
            if (e_type != "depthUpdate") return;

            uint64_t ts = doc["E"].get_uint64();

            ProcessArray(doc["b"], bid_ids_, Side::Buy, ts);
            ProcessArray(doc["a"], ask_ids_, Side::Sell, ts);
        } catch (const simdjson::simdjson_error& e) {
            // Ignore parse errors from other messages
        }
    }

    void ProcessArray(simdjson::ondemand::array arr, std::unordered_map<Price, OrderId>& id_map, Side side, uint64_t ts) {
        for (auto level : arr) {
            auto arr2 = level.get_array();
            auto it = arr2.begin();
            std::string_view p_str = (*it).get_string(); ++it;
            std::string_view q_str = (*it).get_string();

            Price price = ParsePrice(p_str);
            Quantity qty = ParseQty(q_str);

            if (price == 0) continue;

            Tick tick;
            tick.timestamp_ms = ts;
            tick.price = price;
            tick.quantity = qty;
            tick.is_buy = (side == Side::Buy) ? 1 : 0;
            recorder_.GetQueue().TryPush(tick);

            OrderCommand cmd;
            cmd.price = price;
            cmd.quantity = qty;
            cmd.side = side;
            cmd.order_type = OrderType::GoodTillCancel;

            auto map_it = id_map.find(price);
            if (qty == 0) {
                if (map_it != id_map.end()) {
                    cmd.cmd_type = OrderCommand::Type::Cancel;
                    cmd.order_id = map_it->second;
                    in_queue_.TryPush(cmd);
                    id_map.erase(map_it);
                }
            } else {
                if (map_it != id_map.end()) {
                    cmd.cmd_type = OrderCommand::Type::Modify;
                    cmd.order_id = map_it->second;
                    in_queue_.TryPush(cmd);
                } else {
                    cmd.cmd_type = OrderCommand::Type::Add;
                    cmd.order_id = next_id_++;
                    id_map[price] = cmd.order_id;
                    in_queue_.TryPush(cmd);
                }
            }
        }
    }
};

BinanceFeed::BinanceFeed(asio::io_context& ioc, ssl::context& ctx, OrderbookThread::InQueue& in_queue, DataRecorder& recorder)
    : impl_(std::make_shared<Impl>(ioc, ctx, in_queue, recorder)) {}

BinanceFeed::~BinanceFeed() = default;

void BinanceFeed::Run(const std::string& host, const std::string& port, const std::string& symbol) {
    impl_->Run(host, port, symbol);
}

} // namespace hft
