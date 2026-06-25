#pragma once

#include <string>
#include <chrono>
#include <cstdint>
#include <optional>
#include <memory>

class SessionInterface {
public:
    virtual ~SessionInterface() = default;
    virtual void on_passive_fill(uint64_t order_id, double price, uint32_t qty, uint32_t remaining_qty) = 0;
    virtual void on_order_cancelled() = 0;
};

enum class Side { Buy, Sell };
enum class OrderType : uint8_t { Limit, Market };

struct Order {
    uint64_t    id;              // Atomically generated, unique across all threads
    std::string symbol;          // e.g. "AAPL", "TSLA"
    Side        side;
    double      price;
    uint32_t    qty;
    uint32_t    remaining_qty;   // Decremented as partial fills happen
    std::chrono::steady_clock::time_point submitted_at;
    std::chrono::steady_clock::time_point dequeued_at; // Set by worker before calling match()
    OrderType   order_type = OrderType::Limit;
    std::optional<std::chrono::steady_clock::time_point> expires_at;
    std::weak_ptr<SessionInterface> session_ptr;
};

struct Fill {
    uint64_t aggressive_order_id;  // The order that came in and triggered the match
    uint64_t passive_order_id;     // The resting order that got hit
    std::string symbol;
    double   price;
    uint32_t qty;
    std::chrono::steady_clock::time_point filled_at;
    std::chrono::steady_clock::time_point submitted_at; // Embedded from the aggressive order to compute latency
    std::chrono::microseconds queue_latency;  // dequeued_at - submitted_at
    std::chrono::microseconds match_latency;  // filled_at - dequeued_at
};
