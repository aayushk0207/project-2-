#pragma once

#include "order.hpp"
#include <string>
#include <fstream>
#include <mutex>
#include <chrono>
#include <cstring>
#include <cstdio>
#include <algorithm>

enum class EventType : uint8_t {
    OrderSubmitted = 0x01,
    OrderFilled    = 0x02,
    OrderCancelled = 0x03
};

#pragma pack(push, 1)

struct EventHeader {
    uint32_t  magic = 0xDEADBEEF; // sanity check on read
    EventType type;
    uint32_t  payload_size;
    int64_t   timestamp_us; // microseconds since epoch
};

struct WALOrderPayload {
    uint64_t id;
    char     symbol[8];
    uint8_t  side; // 0 = buy, 1 = sell
    double   price;
    uint32_t qty;
    uint32_t remaining_qty;
    int64_t  submitted_at_ticks;
    int64_t  dequeued_at_ticks;
    uint8_t  order_type; // 0 = limit, 1 = market
};

struct WALFillPayload {
    uint64_t aggressive_order_id;
    uint64_t passive_order_id;
    char     symbol[8];
    double   price;
    uint32_t qty;
    int64_t  filled_at_ticks;
    int64_t  submitted_at_ticks;
    int64_t  queue_latency_us;
    int64_t  match_latency_us;
};

#pragma pack(pop)

class WAL {
private:
    std::string   base_path_;
    std::ofstream file_;
    std::mutex    mtx_;
    size_t        max_size_ = 100 * 1024 * 1024; // 100MB limit for rotation
    size_t        current_size_ = 0;

    void rotate() {
        if (file_.is_open()) {
            file_.close();
        }
        
        std::string path1 = base_path_ + ".1";
        std::string path2 = base_path_ + ".2";
        std::string path3 = base_path_ + ".3";

        std::remove(path3.c_str());
        std::rename(path2.c_str(), path3.c_str());
        std::rename(path1.c_str(), path2.c_str());
        std::rename(base_path_.c_str(), path1.c_str());

        file_.open(base_path_, std::ios::binary | std::ios::out | std::ios::app);
        current_size_ = 0;
    }

    void writeEvent(EventType type, const void* payload, uint32_t size) {
        std::lock_guard<std::mutex> lock(mtx_);
        
        uint32_t total_size = sizeof(EventHeader) + size;
        if (current_size_ + total_size > max_size_) {
            rotate();
        }

        EventHeader header;
        header.magic = 0xDEADBEEF;
        header.type = type;
        header.payload_size = size;
        header.timestamp_us = std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::system_clock::now().time_since_epoch()
        ).count();

        if (file_.is_open()) {
            file_.write(reinterpret_cast<const char*>(&header), sizeof(header));
            file_.write(reinterpret_cast<const char*>(payload), size);
            current_size_ += total_size;
        }
    }

public:
    explicit WAL(const std::string& path) : base_path_(path) {
        // Measure initial size if file exists to resume correct size counting
        std::ifstream in(path, std::ios::binary | std::ios::ate);
        if (in.is_open()) {
            current_size_ = in.tellg();
            in.close();
        }
        file_.open(path, std::ios::binary | std::ios::out | std::ios::app);
    }

    ~WAL() {
        std::lock_guard<std::mutex> lock(mtx_);
        if (file_.is_open()) {
            file_.flush();
            file_.close();
        }
    }

    void logOrder(const Order& order) {
        WALOrderPayload payload;
        payload.id = order.id;
        std::memset(payload.symbol, 0, 8);
        std::memcpy(payload.symbol, order.symbol.data(), std::min(order.symbol.size(), size_t(8)));
        payload.side = order.side == Side::Buy ? 0 : 1;
        payload.price = order.price;
        payload.qty = order.qty;
        payload.remaining_qty = order.remaining_qty;
        payload.submitted_at_ticks = order.submitted_at.time_since_epoch().count();
        payload.dequeued_at_ticks = order.dequeued_at.time_since_epoch().count();
        payload.order_type = static_cast<uint8_t>(order.order_type);

        writeEvent(EventType::OrderSubmitted, &payload, sizeof(payload));
    }

    void logFill(const Fill& fill) {
        WALFillPayload payload;
        payload.aggressive_order_id = fill.aggressive_order_id;
        payload.passive_order_id = fill.passive_order_id;
        std::memset(payload.symbol, 0, 8);
        std::memcpy(payload.symbol, fill.symbol.data(), std::min(fill.symbol.size(), size_t(8)));
        payload.price = fill.price;
        payload.qty = fill.qty;
        payload.filled_at_ticks = fill.filled_at.time_since_epoch().count();
        payload.submitted_at_ticks = fill.submitted_at.time_since_epoch().count();
        payload.queue_latency_us = fill.queue_latency.count();
        payload.match_latency_us = fill.match_latency.count();

        writeEvent(EventType::OrderFilled, &payload, sizeof(payload));
    }

    void logCancel(uint64_t order_id) {
        writeEvent(EventType::OrderCancelled, &order_id, sizeof(order_id));
    }

    void flush() {
        std::lock_guard<std::mutex> lock(mtx_);
        if (file_.is_open()) {
            file_.flush();
        }
    }
};
