#pragma once

#include "book_registry.hpp"
#include "trade_feed.hpp"
#include "thread_pool.hpp"
#include "order.hpp"
#include <atomic>
#include <random>
#include <thread>
#include <vector>
#include <chrono>
#include <cmath>
#include <iostream>
#include <mutex>
#include <algorithm>

struct SavedOrderInfo {
    uint64_t id;
    std::string symbol;
};

class Simulation {
private:
    // Order of members is critical for safe reverse destruction order.
    BookRegistry             registry_;
    TradeFeed                feed_;
    ThreadPool               pool_;
    std::atomic<uint64_t>    next_order_id_{1};
    std::vector<std::string> symbols_;

    // For cancellation demo
    std::vector<SavedOrderInfo> recent_orders_;
    std::mutex                  recent_orders_mtx_;

    Order generateRandomOrder() {
        // Thread-local random generator to avoid cross-thread contention
        thread_local std::mt19937 gen(std::random_device{}());
        std::uniform_int_distribution<size_t> sym_dist(0, symbols_.size() - 1);
        std::uniform_int_distribution<int> side_dist(0, 1);
        std::uniform_real_distribution<double> price_dist(98.0, 102.0);
        std::uniform_int_distribution<uint32_t> qty_dist(10, 500);

        const std::string& symbol = symbols_[sym_dist(gen)];
        Side side = side_dist(gen) == 0 ? Side::Buy : Side::Sell;
        
        // Round to 2 decimal places to increase probability of overlapping prices/matching
        double price = std::round(price_dist(gen) * 100.0) / 100.0;
        uint32_t qty = qty_dist(gen);
        uint64_t id = next_order_id_.fetch_add(1, std::memory_order_relaxed);

        // Save to recent_orders_ for cancellation demo
        {
            std::lock_guard<std::mutex> lock(recent_orders_mtx_);
            if (recent_orders_.size() < 1000) {
                recent_orders_.push_back({id, symbol});
            } else {
                std::uniform_int_distribution<size_t> dist(0, 999);
                recent_orders_[dist(gen)] = {id, symbol};
            }
        }

        return Order{
            .id = id,
            .symbol = symbol,
            .side = side,
            .price = price,
            .qty = qty,
            .remaining_qty = qty,
            .submitted_at = std::chrono::steady_clock::now(),
            .dequeued_at = {},
            .order_type = OrderType::Limit,
            .expires_at = std::nullopt,
            .session_ptr = {}
        };
    }

public:
    Simulation(size_t num_workers, size_t num_symbols)
        : pool_(num_workers) {
        
        std::vector<std::string> available_symbols = {
            "AAPL", "TSLA", "GOOG", "AMZN", "MSFT", "META", "NVDA", "AMD"
        };

        for (size_t i = 0; i < num_symbols; ++i) {
            std::string sym = available_symbols[i % available_symbols.size()];
            if (i >= available_symbols.size()) {
                sym += std::to_string(i / available_symbols.size());
            }
            symbols_.push_back(sym);
            registry_.registerSymbol(sym);
        }
    }

    void run(size_t num_client_threads, std::chrono::seconds duration) {
        std::vector<std::jthread> clients;
        clients.reserve(num_client_threads);

        for (size_t i = 0; i < num_client_threads; ++i) {
            clients.emplace_back([this](std::stop_token stop_token) {
                while (!stop_token.stop_requested()) {
                    Order order = generateRandomOrder();
                    pool_.submit([order, this]() mutable {
                        order.dequeued_at = std::chrono::steady_clock::now();
                        try {
                            auto& book = registry_.getBook(order.symbol);
                            auto fills = book.match(order);
                            if (!fills.empty()) {
                                feed_.publish(fills);
                            }
                        } catch (const std::exception& e) {
                            std::cerr << "Simulation Match Error: " << e.what() << std::endl;
                        }
                    });
                    // Small yield to balance submissions
                    std::this_thread::yield();
                }
            });
        }

        // Run for the designated duration
        std::this_thread::sleep_for(duration);

        // Stopping and joining clients first so no more tasks are produced
        clients.clear();

        // Cancellation demo
        std::cout << "\n--- Order Cancellation Demo ---\n";
        std::vector<SavedOrderInfo> sample;
        {
            std::lock_guard<std::mutex> lock(recent_orders_mtx_);
            if (!recent_orders_.empty()) {
                thread_local std::mt19937 g(std::random_device{}());
                auto copy = recent_orders_;
                std::shuffle(copy.begin(), copy.end(), g);
                size_t num_to_pick = std::min(copy.size(), size_t(10));
                sample.assign(copy.begin(), copy.begin() + num_to_pick);
            }
        }

        int succeeded = 0;
        int failed = 0;
        for (const auto& info : sample) {
            auto& book = registry_.getBook(info.symbol);
            if (book.cancel(info.id)) {
                succeeded++;
            } else {
                failed++;
            }
        }
        std::cout << "Cancellation attempts: " << sample.size() << "\n";
        std::cout << "  Succeeded (cancelled resting order): " << succeeded << "\n";
        std::cout << "  Failed (already filled or not found): " << failed << "\n";
        std::cout << "--------------------------------\n\n";
    }

    void print_results() const {
        feed_.print_stats();
        std::cout << "  Tasks Completed:   " << pool_.tasks_completed() << " matching tasks\n";
    }

    uint64_t get_total_fills() const {
        return feed_.get_total_fills();
    }
};
