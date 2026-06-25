#include "order_book.hpp"
#include <iostream>
#include <cassert>

void test_price_priority_and_partial_fills() {
    std::cout << "Running test_price_priority_and_partial_fills...\n";
    OrderBook book;

    // Create two buy orders at different price levels
    Order buy1{
        .id = 1,
        .symbol = "AAPL",
        .side = Side::Buy,
        .price = 100.0,
        .qty = 50,
        .remaining_qty = 50,
        .submitted_at = std::chrono::steady_clock::now(),
        .dequeued_at = std::chrono::steady_clock::now(),
        .order_type = OrderType::Limit,
        .expires_at = std::nullopt,
        .session_ptr = {}
    };
    Order buy2{
        .id = 2,
        .symbol = "AAPL",
        .side = Side::Buy,
        .price = 101.0, // Higher bid price
        .qty = 75,
        .remaining_qty = 75,
        .submitted_at = std::chrono::steady_clock::now(),
        .dequeued_at = std::chrono::steady_clock::now(),
        .order_type = OrderType::Limit,
        .expires_at = std::nullopt,
        .session_ptr = {}
    };

    auto fills1 = book.match(buy1);
    assert(fills1.empty());
    assert(book.best_bid() == 100.0);
    assert(book.depth() == 1);

    auto fills2 = book.match(buy2);
    assert(fills2.empty());
    assert(book.best_bid() == 101.0); // Highest bid is 101.0
    assert(book.depth() == 2);

    // Large sell order that should fill both at descending price levels (101.0 first, then 100.0)
    Order sell{
        .id = 3,
        .symbol = "AAPL",
        .side = Side::Sell,
        .price = 99.0, // Sell at 99.0 (marketable limit order)
        .qty = 100,
        .remaining_qty = 100,
        .submitted_at = std::chrono::steady_clock::now(),
        .dequeued_at = std::chrono::steady_clock::now(),
        .order_type = OrderType::Limit,
        .expires_at = std::nullopt,
        .session_ptr = {}
    };

    auto fills = book.match(sell);
    // Should result in 2 fills:
    // 1st fill: 75 qty against order 2 at 101.0
    // 2nd fill: 25 qty against order 1 at 100.0
    assert(fills.size() == 2);

    assert(fills[0].aggressive_order_id == 3);
    assert(fills[0].passive_order_id == 2);
    assert(fills[0].price == 101.0);
    assert(fills[0].qty == 75);

    assert(fills[1].aggressive_order_id == 3);
    assert(fills[1].passive_order_id == 1);
    assert(fills[1].price == 100.0);
    assert(fills[1].qty == 25);

    // After match, buy2 is fully filled. buy1 has 25 remaining at 100.0.
    assert(book.best_bid() == 100.0);
    assert(book.depth() == 1);

    // Fill the remaining buy order to verify depth becomes 0
    Order sell_remaining{
        .id = 4,
        .symbol = "AAPL",
        .side = Side::Sell,
        .price = 100.0,
        .qty = 25,
        .remaining_qty = 25,
        .submitted_at = std::chrono::steady_clock::now(),
        .dequeued_at = std::chrono::steady_clock::now(),
        .order_type = OrderType::Limit,
        .expires_at = std::nullopt,
        .session_ptr = {}
    };
    book.match(sell_remaining);
    assert(book.depth() == 0);

    std::cout << "test_price_priority_and_partial_fills passed.\n";
}

void test_time_priority() {
    std::cout << "Running test_time_priority...\n";
    OrderBook book;

    // Two buy orders at the SAME price level, submitted in order
    Order buy1{
        .id = 1,
        .symbol = "AAPL",
        .side = Side::Buy,
        .price = 150.0,
        .qty = 100,
        .remaining_qty = 100,
        .submitted_at = std::chrono::steady_clock::now(),
        .dequeued_at = std::chrono::steady_clock::now(),
        .order_type = OrderType::Limit,
        .expires_at = std::nullopt,
        .session_ptr = {}
    };
    Order buy2{
        .id = 2,
        .symbol = "AAPL",
        .side = Side::Buy,
        .price = 150.0,
        .qty = 100,
        .remaining_qty = 100,
        .submitted_at = std::chrono::steady_clock::now(),
        .dequeued_at = std::chrono::steady_clock::now(),
        .order_type = OrderType::Limit,
        .expires_at = std::nullopt,
        .session_ptr = {}
    };

    book.match(buy1);
    book.match(buy2);
    assert(book.best_bid() == 150.0);
    assert(book.depth() == 2);

    // Sell order that matches 150 qty. It should fully fill buy1 first (time priority), then partially fill buy2.
    Order sell{
        .id = 3,
        .symbol = "AAPL",
        .side = Side::Sell,
        .price = 150.0,
        .qty = 150,
        .remaining_qty = 150,
        .submitted_at = std::chrono::steady_clock::now(),
        .dequeued_at = std::chrono::steady_clock::now(),
        .order_type = OrderType::Limit,
        .expires_at = std::nullopt,
        .session_ptr = {}
    };

    auto fills = book.match(sell);
    assert(fills.size() == 2);

    // 1st fill must be buy1 (id 1)
    assert(fills[0].passive_order_id == 1);
    assert(fills[0].qty == 100);

    // 2nd fill must be buy2 (id 2)
    assert(fills[1].passive_order_id == 2);
    assert(fills[1].qty == 50);

    // Check remaining book state: buy2 has 50 remaining at 150.0
    assert(book.best_bid() == 150.0);
    assert(book.depth() == 1);

    // Fill the remaining buy order to verify depth becomes 0
    Order sell_remaining{
        .id = 4,
        .symbol = "AAPL",
        .side = Side::Sell,
        .price = 150.0,
        .qty = 50,
        .remaining_qty = 50,
        .submitted_at = std::chrono::steady_clock::now(),
        .dequeued_at = std::chrono::steady_clock::now(),
        .order_type = OrderType::Limit,
        .expires_at = std::nullopt,
        .session_ptr = {}
    };
    book.match(sell_remaining);
    assert(book.depth() == 0);

    std::cout << "test_time_priority passed.\n";
}

void test_cancel() {
    std::cout << "Running test_cancel...\n";
    OrderBook book;
    Order buy{
        .id = 1,
        .symbol = "AAPL",
        .side = Side::Buy,
        .price = 100.0,
        .qty = 50,
        .remaining_qty = 50,
        .submitted_at = std::chrono::steady_clock::now(),
        .dequeued_at = std::chrono::steady_clock::now(),
        .order_type = OrderType::Limit,
        .expires_at = std::nullopt,
        .session_ptr = {}
    };
    book.match(buy);
    assert(book.depth() == 1);

    // Cancel valid resting order
    assert(book.cancel(1) == true);
    assert(book.depth() == 0);

    // Cancel invalid/already-filled order
    assert(book.cancel(1) == false);
    assert(book.cancel(999) == false);
    std::cout << "test_cancel passed.\n";
}

int main() {
    test_price_priority_and_partial_fills();
    test_time_priority();
    test_cancel();
    std::cout << "All OrderBook tests passed successfully!\n";
    return 0;
}
