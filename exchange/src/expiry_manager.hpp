#pragma once

#include "book_registry.hpp"
#include "trade_feed.hpp"
#include <chrono>
#include <queue>
#include <vector>
#include <mutex>
#include <thread>
#include <string>

class ExpiryManager {
private:
    struct ExpiryEntry {
        std::chrono::steady_clock::time_point expires_at;
        uint64_t order_id;
        std::string symbol;

        bool operator>(const ExpiryEntry& other) const {
            return expires_at > other.expires_at;
        }
    };

    // min-heap: soonest expiry at top
    std::priority_queue<
        ExpiryEntry,
        std::vector<ExpiryEntry>,
        std::greater<ExpiryEntry>> heap_;

    std::mutex   mtx_;
    std::jthread reaper_;
    BookRegistry& registry_;
    TradeFeed&    feed_;

    void reaperLoop(std::stop_token st) {
        while (!st.stop_requested()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            if (st.stop_requested()) {
                break;
            }

            auto now = std::chrono::steady_clock::now();
            std::vector<ExpiryEntry> to_cancel;

            {
                std::lock_guard<std::mutex> lock(mtx_);
                while (!heap_.empty() && heap_.top().expires_at <= now) {
                    to_cancel.push_back(heap_.top());
                    heap_.pop();
                }
            }

            for (const auto& entry : to_cancel) {
                try {
                    auto& book = registry_.getBook(entry.symbol);
                    if (book.cancel(entry.order_id)) {
                        feed_.increment_cancelled();
                        feed_.log_cancel(entry.order_id);
                    }
                } catch (...) {}
            }
        }
    }

public:
    ExpiryManager(BookRegistry& registry, TradeFeed& feed)
        : registry_(registry), feed_(feed) {
        reaper_ = std::jthread([this](std::stop_token st) { reaperLoop(st); });
    }

    void registerExpiry(uint64_t order_id, const std::string& symbol,
                        std::chrono::steady_clock::time_point expires_at) {
        std::lock_guard<std::mutex> lock(mtx_);
        heap_.push(ExpiryEntry{expires_at, order_id, symbol});
    }
};
