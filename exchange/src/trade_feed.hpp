#pragma once

#include "safe_queue.hpp"
#include "order.hpp"
#include "wal.hpp"
#include <atomic>
#include <thread>
#include <vector>
#include <chrono>
#include <iostream>
#include <iomanip>
#include <unordered_map>
#include <memory>
#include <mutex>

inline WAL& get_dummy_wal() {
#ifdef _WIN32
    static WAL dummy_wal("nul");
#else
    static WAL dummy_wal("/dev/null");
#endif
    return dummy_wal;
}

struct Stats {
    std::atomic<uint64_t> total_fills{0};
    std::atomic<uint64_t> total_volume{0};
    std::atomic<uint64_t> total_cancelled{0};
    std::atomic<int64_t>  total_queue_latency_us{0};
    std::atomic<int64_t>  total_match_latency_us{0};
    
    // Latency histogram buckets (applied to match_latency only)
    std::atomic<uint64_t> bucket_lt_100us{0};
    std::atomic<uint64_t> bucket_100_500us{0};
    std::atomic<uint64_t> bucket_500_1ms{0};
    std::atomic<uint64_t> bucket_gt_1ms{0};

    mutable std::mutex map_mtx;
    std::unordered_map<std::string, std::shared_ptr<std::atomic<double>>> last_price;
    std::unordered_map<std::string, std::shared_ptr<std::atomic<uint64_t>>> fill_count_per_symbol;
    std::unordered_map<std::string, std::shared_ptr<std::atomic<uint64_t>>> volume_per_symbol;

    void update_fill(const std::string& symbol, double price, uint32_t qty) {
        std::shared_ptr<std::atomic<double>> lp;
        std::shared_ptr<std::atomic<uint64_t>> fc;
        std::shared_ptr<std::atomic<uint64_t>> vol;
        
        {
            std::lock_guard<std::mutex> lock(map_mtx);
            auto& lp_ptr = last_price[symbol];
            if (!lp_ptr) lp_ptr = std::make_shared<std::atomic<double>>(0.0);
            lp = lp_ptr;
            
            auto& fc_ptr = fill_count_per_symbol[symbol];
            if (!fc_ptr) fc_ptr = std::make_shared<std::atomic<uint64_t>>(0);
            fc = fc_ptr;
            
            auto& vol_ptr = volume_per_symbol[symbol];
            if (!vol_ptr) vol_ptr = std::make_shared<std::atomic<uint64_t>>(0);
            vol = vol_ptr;
        }
        
        lp->store(price, std::memory_order_relaxed);
        fc->fetch_add(1, std::memory_order_relaxed);
        vol->fetch_add(qty, std::memory_order_relaxed);
    }

    double get_last_price(const std::string& symbol) const {
        std::lock_guard<std::mutex> lock(map_mtx);
        auto it = last_price.find(symbol);
        if (it == last_price.end() || !it->second) return 0.0;
        return it->second->load(std::memory_order_relaxed);
    }
    
    uint64_t get_fill_count(const std::string& symbol) const {
        std::lock_guard<std::mutex> lock(map_mtx);
        auto it = fill_count_per_symbol.find(symbol);
        if (it == fill_count_per_symbol.end() || !it->second) return 0;
        return it->second->load(std::memory_order_relaxed);
    }
    
    uint64_t get_volume(const std::string& symbol) const {
        std::lock_guard<std::mutex> lock(map_mtx);
        auto it = volume_per_symbol.find(symbol);
        if (it == volume_per_symbol.end() || !it->second) return 0;
        return it->second->load(std::memory_order_relaxed);
    }
};

class TradeFeed {
private:
    SafeQueue<Fill>  queue_;
    Stats            stats_;
    WAL&             wal_;
    std::jthread     consumer_;

    void consume() {
        while (true) {
            auto fill_opt = queue_.dequeue();
            if (!fill_opt) {
                break;
            }
            const auto& fill = *fill_opt;

            auto q_lat = fill.queue_latency.count();
            auto m_lat = fill.match_latency.count();

            stats_.total_fills.fetch_add(1, std::memory_order_relaxed);
            stats_.total_volume.fetch_add(fill.qty, std::memory_order_relaxed);
            stats_.total_queue_latency_us.fetch_add(q_lat, std::memory_order_relaxed);
            stats_.total_match_latency_us.fetch_add(m_lat, std::memory_order_relaxed);

            // Histogram on match_latency only
            if (m_lat < 100) {
                stats_.bucket_lt_100us.fetch_add(1, std::memory_order_relaxed);
            } else if (m_lat < 500) {
                stats_.bucket_100_500us.fetch_add(1, std::memory_order_relaxed);
            } else if (m_lat < 1000) {
                stats_.bucket_500_1ms.fetch_add(1, std::memory_order_relaxed);
            } else {
                stats_.bucket_gt_1ms.fetch_add(1, std::memory_order_relaxed);
            }

            stats_.update_fill(fill.symbol, fill.price, fill.qty);

            wal_.logFill(fill);
        }
    }

public:
    TradeFeed(WAL& wal) : wal_(wal) {
        consumer_ = std::jthread([this]() { consume(); });
    }

    TradeFeed() : wal_(get_dummy_wal()) {
        consumer_ = std::jthread([this]() { consume(); });
    }

    ~TradeFeed() {
        queue_.close();
    }

    // Disable copy/move
    TradeFeed(const TradeFeed&) = delete;
    TradeFeed& operator=(const TradeFeed&) = delete;
    TradeFeed(TradeFeed&&) = delete;
    TradeFeed& operator=(TradeFeed&&) = delete;

    void publish(const std::vector<Fill>& fills) {
        for (const auto& fill : fills) {
            queue_.enqueue(fill);
        }
    }

    void print_stats() const {
        uint64_t tf = stats_.total_fills.load(std::memory_order_relaxed);
        uint64_t tv = stats_.total_volume.load(std::memory_order_relaxed);
        int64_t tq = stats_.total_queue_latency_us.load(std::memory_order_relaxed);
        int64_t tm = stats_.total_match_latency_us.load(std::memory_order_relaxed);

        double mean_q_latency = tf > 0 ? static_cast<double>(tq) / tf : 0.0;
        double mean_m_latency = tf > 0 ? static_cast<double>(tm) / tf : 0.0;

        std::cout << std::fixed << std::setprecision(2);
        std::cout << "  Total Fills:       " << tf << "\n";
        std::cout << "  Total Volume:      " << tv << " shares\n";
        std::cout << "  Mean Queue Latency:" << mean_q_latency << " us\n";
        std::cout << "  Mean Match Latency:" << mean_m_latency << " us\n";
        std::cout << "  Latency Histogram (Match Latency only):\n";
        std::cout << "    <100us:          " << stats_.bucket_lt_100us.load(std::memory_order_relaxed) << "\n";
        std::cout << "    100-500us:       " << stats_.bucket_100_500us.load(std::memory_order_relaxed) << "\n";
        std::cout << "    500us-1ms:       " << stats_.bucket_500_1ms.load(std::memory_order_relaxed) << "\n";
        std::cout << "    >1ms:            " << stats_.bucket_gt_1ms.load(std::memory_order_relaxed) << "\n";
    }

    // For programmatic assertions in tests or verification
    uint64_t get_total_fills() const {
        return stats_.total_fills.load(std::memory_order_relaxed);
    }

    uint64_t get_total_volume() const {
        return stats_.total_volume.load(std::memory_order_relaxed);
    }

    double get_last_price(const std::string& symbol) const {
        return stats_.get_last_price(symbol);
    }

    uint64_t get_fill_count(const std::string& symbol) const {
        return stats_.get_fill_count(symbol);
    }

    uint64_t get_volume(const std::string& symbol) const {
        return stats_.get_volume(symbol);
    }

    void increment_cancelled() {
        stats_.total_cancelled.fetch_add(1, std::memory_order_relaxed);
    }

    void log_cancel(uint64_t order_id) {
        wal_.logCancel(order_id);
    }
};
