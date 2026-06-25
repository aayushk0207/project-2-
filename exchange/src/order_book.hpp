#pragma once

#include "order.hpp"
#include <map>
#include <queue>
#include <mutex>
#include <shared_mutex>
#include <vector>
#include <algorithm>
#include <chrono>
#include <unordered_map>

struct PriceLevel {
    double   price;
    uint32_t total_qty;
    uint32_t order_count;
};

struct BookSnapshot {
    std::vector<PriceLevel> bids; // up to 5, best first
    std::vector<PriceLevel> asks; // up to 5, best first
};

class OrderBook {
private:
    std::map<double, std::queue<Order>, std::greater<double>> bids_; // Highest bid at begin()
    std::map<double, std::queue<Order>>                       asks_; // Lowest ask at begin()
    std::unordered_map<uint64_t, std::pair<Side, double>>     order_index_; // maps order_id -> (side, price)
    mutable std::shared_mutex mtx_;

public:
    OrderBook() = default;

    // Disable copy/move
    OrderBook(const OrderBook&) = delete;
    OrderBook& operator=(const OrderBook&) = delete;
    OrderBook(OrderBook&&) = delete;
    OrderBook& operator=(OrderBook&&) = delete;

    std::vector<Fill> match(Order order) {
        std::vector<Fill> fills;
        std::lock_guard<std::shared_mutex> lock(mtx_);

        if (order.side == Side::Buy) {
            while (!asks_.empty() && order.remaining_qty > 0) {
                auto it = asks_.begin();
                double ask_price = it->first;
                if (order.order_type != OrderType::Market && ask_price > order.price) {
                    break;
                }
                auto& queue = it->second;
                while (!queue.empty() && order.remaining_qty > 0) {
                    auto& resting = queue.front();
                    uint32_t filled_qty = std::min(order.remaining_qty, resting.remaining_qty);
                    order.remaining_qty -= filled_qty;
                    resting.remaining_qty -= filled_qty;

                    auto filled_now = std::chrono::steady_clock::now();
                    fills.push_back(Fill{
                        .aggressive_order_id = order.id,
                        .passive_order_id = resting.id,
                        .symbol = order.symbol,
                        .price = ask_price,
                        .qty = filled_qty,
                        .filled_at = filled_now,
                        .submitted_at = order.submitted_at,
                        .queue_latency = std::chrono::duration_cast<std::chrono::microseconds>(
                            order.dequeued_at - order.submitted_at),
                        .match_latency = std::chrono::duration_cast<std::chrono::microseconds>(
                            filled_now - order.dequeued_at)
                    });

                    if (auto s = resting.session_ptr.lock()) {
                        s->on_passive_fill(resting.id, ask_price, filled_qty, resting.remaining_qty);
                    }

                    if (resting.remaining_qty == 0) {
                        order_index_.erase(resting.id);
                        queue.pop();
                    }
                }
                if (queue.empty()) {
                    asks_.erase(it);
                }
            }
            if (order.remaining_qty > 0 && order.order_type != OrderType::Market) {
                bids_[order.price].push(order);
                order_index_[order.id] = {order.side, order.price};
            }
        } else { // Side::Sell
            while (!bids_.empty() && order.remaining_qty > 0) {
                auto it = bids_.begin();
                double bid_price = it->first;
                if (order.order_type != OrderType::Market && bid_price < order.price) {
                    break;
                }
                auto& queue = it->second;
                while (!queue.empty() && order.remaining_qty > 0) {
                    auto& resting = queue.front();
                    uint32_t filled_qty = std::min(order.remaining_qty, resting.remaining_qty);
                    order.remaining_qty -= filled_qty;
                    resting.remaining_qty -= filled_qty;

                    auto filled_now = std::chrono::steady_clock::now();
                    fills.push_back(Fill{
                        .aggressive_order_id = order.id,
                        .passive_order_id = resting.id,
                        .symbol = order.symbol,
                        .price = bid_price,
                        .qty = filled_qty,
                        .filled_at = filled_now,
                        .submitted_at = order.submitted_at,
                        .queue_latency = std::chrono::duration_cast<std::chrono::microseconds>(
                            order.dequeued_at - order.submitted_at),
                        .match_latency = std::chrono::duration_cast<std::chrono::microseconds>(
                            filled_now - order.dequeued_at)
                    });

                    if (auto s = resting.session_ptr.lock()) {
                        s->on_passive_fill(resting.id, bid_price, filled_qty, resting.remaining_qty);
                    }

                    if (resting.remaining_qty == 0) {
                        order_index_.erase(resting.id);
                        queue.pop();
                    }
                }
                if (queue.empty()) {
                    bids_.erase(it);
                }
            }
            if (order.remaining_qty > 0 && order.order_type != OrderType::Market) {
                asks_[order.price].push(order);
                order_index_[order.id] = {order.side, order.price};
            }
        }

        return fills;
    }

    bool cancel(uint64_t order_id) {
        std::lock_guard<std::shared_mutex> lock(mtx_);

        auto it = order_index_.find(order_id);
        if (it == order_index_.end()) {
            return false; // already filled or doesn't exist
        }

        auto [side, price] = it->second;
        std::shared_ptr<SessionInterface> session_to_notify;
        if (side == Side::Buy) {
            auto level_it = bids_.find(price);
            if (level_it != bids_.end()) {
                auto& q = level_it->second;
                std::queue<Order> rebuilt;
                while (!q.empty()) {
                    if (q.front().id != order_id) {
                        rebuilt.push(std::move(q.front()));
                    } else {
                        session_to_notify = q.front().session_ptr.lock();
                    }
                    q.pop();
                }
                q = std::move(rebuilt);
                if (q.empty()) {
                    bids_.erase(level_it);
                }
            }
        } else {
            auto level_it = asks_.find(price);
            if (level_it != asks_.end()) {
                auto& q = level_it->second;
                std::queue<Order> rebuilt;
                while (!q.empty()) {
                    if (q.front().id != order_id) {
                        rebuilt.push(std::move(q.front()));
                    } else {
                        session_to_notify = q.front().session_ptr.lock();
                    }
                    q.pop();
                }
                q = std::move(rebuilt);
                if (q.empty()) {
                    asks_.erase(level_it);
                }
            }
        }

        order_index_.erase(it);
        if (session_to_notify) {
            session_to_notify->on_order_cancelled();
        }
        return true;
    }

    double best_bid() const {
        std::shared_lock<std::shared_mutex> lock(mtx_);
        if (bids_.empty()) {
            return 0.0;
        }
        return bids_.begin()->first;
    }

    double best_ask() const {
        std::shared_lock<std::shared_mutex> lock(mtx_);
        if (asks_.empty()) {
            return 0.0;
        }
        return asks_.begin()->first;
    }

    size_t depth() const {
        std::shared_lock<std::shared_mutex> lock(mtx_);
        size_t total_resting = 0;
        for (const auto& [price, queue] : bids_) {
            total_resting += queue.size();
        }
        for (const auto& [price, queue] : asks_) {
            total_resting += queue.size();
        }
        return total_resting;
    }

    // Helper for QueryDepth TCP message
    void get_depth_info(uint32_t& bid_levels, uint32_t& ask_levels, uint32_t& total_bid_qty, uint32_t& total_ask_qty, double& best_bid_val, double& best_ask_val) const {
        std::shared_lock<std::shared_mutex> lock(mtx_);
        bid_levels = bids_.size();
        ask_levels = asks_.size();
        
        total_bid_qty = 0;
        for (const auto& [price, queue] : bids_) {
            auto q_copy = queue;
            while (!q_copy.empty()) {
                total_bid_qty += q_copy.front().remaining_qty;
                q_copy.pop();
            }
        }

        total_ask_qty = 0;
        for (const auto& [price, queue] : asks_) {
            auto q_copy = queue;
            while (!q_copy.empty()) {
                total_ask_qty += q_copy.front().remaining_qty;
                q_copy.pop();
            }
        }

        best_bid_val = bids_.empty() ? 0.0 : bids_.begin()->first;
        best_ask_val = asks_.empty() ? 0.0 : asks_.begin()->first;
    }

    BookSnapshot getTopLevels(size_t n) const {
        std::shared_lock<std::shared_mutex> lock(mtx_);
        BookSnapshot snapshot;
        
        size_t bid_count = 0;
        for (auto it = bids_.begin(); it != bids_.end() && bid_count < n; ++it) {
            double price = it->first;
            const auto& queue = it->second;
            uint32_t total_qty = 0;
            uint32_t order_count = 0;
            auto q_copy = queue;
            while (!q_copy.empty()) {
                total_qty += q_copy.front().remaining_qty;
                order_count++;
                q_copy.pop();
            }
            if (total_qty > 0) {
                snapshot.bids.push_back(PriceLevel{price, total_qty, order_count});
                bid_count++;
            }
        }
        
        size_t ask_count = 0;
        for (auto it = asks_.begin(); it != asks_.end() && ask_count < n; ++it) {
            double price = it->first;
            const auto& queue = it->second;
            uint32_t total_qty = 0;
            uint32_t order_count = 0;
            auto q_copy = queue;
            while (!q_copy.empty()) {
                total_qty += q_copy.front().remaining_qty;
                order_count++;
                q_copy.pop();
            }
            if (total_qty > 0) {
                snapshot.asks.push_back(PriceLevel{price, total_qty, order_count});
                ask_count++;
            }
        }
        
        return snapshot;
    }
};
