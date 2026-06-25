#pragma once

#include "order.hpp"
#include <cstdint>

struct RiskLimits {
    uint32_t max_order_qty    = 10000;   // reject single orders above this
    double   max_order_value  = 1000000; // reject orders where price*qty exceeds this
    uint32_t max_open_orders  = 50;      // per client session
};

class RiskChecker {
private:
    RiskLimits limits_;

public:
    explicit RiskChecker(RiskLimits limits = {}) : limits_(limits) {}

    enum class Rejection : uint8_t {
        None = 0,
        QtyTooLarge,
        ValueTooLarge,
        TooManyOpenOrders
    };

    Rejection check(const Order& order, uint32_t current_open_orders) const {
        if (order.qty > limits_.max_order_qty) {
            return Rejection::QtyTooLarge;
        }

        if (order.order_type == OrderType::Limit) {
            double value = order.price * order.qty;
            if (value > limits_.max_order_value) {
                return Rejection::ValueTooLarge;
            }
        }

        if (current_open_orders >= limits_.max_open_orders) {
            return Rejection::TooManyOpenOrders;
        }

        return Rejection::None;
    }
};
