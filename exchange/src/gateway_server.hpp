#pragma once

#include "session.hpp"
#include "book_registry.hpp"
#include "thread_pool.hpp"
#include "trade_feed.hpp"
#include "wal.hpp"
#include <asio.hpp>
#include <thread>
#include <vector>
#include <atomic>
#include <iostream>
#include <memory>

class GatewayServer {
private:
    asio::io_context          io_ctx_;
    asio::ip::tcp::acceptor   acceptor_;
    BookRegistry&             registry_;
    ThreadPool&               pool_;
    TradeFeed&                feed_;
    WAL&                      wal_;
    ExpiryManager&            expiry_manager_;
    std::atomic<uint64_t>     next_order_id_{1};
    std::jthread              io_thread_; // runs io_ctx_.run()
    
    std::vector<std::string>  symbols_;

    void acceptNext() {
        acceptor_.async_accept(
            [this](std::error_code ec, asio::ip::tcp::socket socket) {
                if (!ec) {
                    std::make_shared<Session>(
                        std::move(socket), registry_, pool_, feed_, next_order_id_, wal_, expiry_manager_
                    )->start();
                }
                acceptNext();
            });
    }

public:
    GatewayServer(uint16_t port, BookRegistry& registry, ThreadPool& pool, TradeFeed& feed, WAL& wal, ExpiryManager& expiry_manager)
        : acceptor_(io_ctx_, asio::ip::tcp::endpoint(asio::ip::tcp::v4(), port)),
          registry_(registry), pool_(pool), feed_(feed), wal_(wal), expiry_manager_(expiry_manager) {
        
        symbols_ = {"AAPL", "TSLA", "GOOG", "AMZN", "MSFT", "META", "NVDA", "AMD"};
        for (const auto& sym : symbols_) {
            registry_.registerSymbol(sym);
        }
    }

    void start() {
        acceptNext();
        io_thread_ = std::jthread([this]() {
            try {
                io_ctx_.run();
            } catch (const std::exception& e) {
                std::cerr << "GatewayServer IO Loop Exception: " << e.what() << std::endl;
            }
        });
        std::cout << "Gateway listening on port 9001" << std::endl;
    }

    void stop() {
        io_ctx_.stop();
        if (io_thread_.joinable()) {
            io_thread_.join();
        }
    }
};
