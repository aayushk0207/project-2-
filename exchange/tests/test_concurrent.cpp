#include "order_book.hpp"
#include "thread_pool.hpp"
#include "safe_queue.hpp"
#include <iostream>
#include <cassert>
#include <thread>
#include <vector>
#include <atomic>
#include <unordered_set>
#include <algorithm>
#include <mutex>

void test_no_fills_lost() {
    std::cout << "Running test_no_fills_lost...\n";
    OrderBook book;
    const int num_buy_threads = 4;
    const int buys_per_thread = 2500;
    const int total_buys = num_buy_threads * buys_per_thread;

    std::atomic<uint64_t> buy_id_counter{1};
    std::atomic<uint64_t> sell_id_counter{20000};

    // Shared thread-safe vector to collect all fills
    std::vector<Fill> all_fills;
    std::mutex fills_mtx;

    auto submit_buys = [&]() {
        for (int i = 0; i < buys_per_thread; ++i) {
            uint64_t id = buy_id_counter.fetch_add(1, std::memory_order_relaxed);
            Order buy{
                .id = id,
                .symbol = "TEST",
                .side = Side::Buy,
                .price = 100.0,
                .qty = 1,
                .remaining_qty = 1,
                .submitted_at = std::chrono::steady_clock::now(),
                .dequeued_at = std::chrono::steady_clock::now(),
                .order_type = OrderType::Limit,
                .expires_at = std::nullopt,
                .session_ptr = {}
            };
            auto fills = book.match(buy);
            if (!fills.empty()) {
                std::lock_guard<std::mutex> lock(fills_mtx);
                all_fills.insert(all_fills.end(), fills.begin(), fills.end());
            }
        }
    };

    auto submit_sells = [&]() {
        for (int i = 0; i < total_buys; ++i) {
            uint64_t id = sell_id_counter.fetch_add(1, std::memory_order_relaxed);
            Order sell{
                .id = id,
                .symbol = "TEST",
                .side = Side::Sell,
                .price = 99.0, // crosses and fills against resting buys
                .qty = 1,
                .remaining_qty = 1,
                .submitted_at = std::chrono::steady_clock::now(),
                .dequeued_at = std::chrono::steady_clock::now(),
                .order_type = OrderType::Limit,
                .expires_at = std::nullopt,
                .session_ptr = {}
            };
            auto fills = book.match(sell);
            if (!fills.empty()) {
                std::lock_guard<std::mutex> lock(fills_mtx);
                all_fills.insert(all_fills.end(), fills.begin(), fills.end());
            }
        }
    };

    // Spawn threads
    std::vector<std::jthread> threads;
    threads.reserve(num_buy_threads + 1);

    for (int i = 0; i < num_buy_threads; ++i) {
        threads.emplace_back(submit_buys);
    }
    threads.emplace_back(submit_sells);

    // Wait for all to finish
    threads.clear();

    // Sum filled quantity
    uint32_t total_filled_qty = 0;
    std::unordered_set<uint64_t> passive_ids;
    bool duplication_detected = false;

    for (const auto& fill : all_fills) {
        total_filled_qty += fill.qty;
        if (passive_ids.count(fill.passive_order_id) > 0) {
            duplication_detected = true;
        }
        passive_ids.insert(fill.passive_order_id);
    }

    assert(total_filled_qty == 10000);
    assert(!duplication_detected);
    assert(book.depth() == 0); // All orders matched, depth is 0
    std::cout << "test_no_fills_lost passed. Total Fills: " << all_fills.size() << "\n";
}

void test_no_tasks_lost_thread_pool() {
    std::cout << "Running test_no_tasks_lost_thread_pool...\n";
    std::atomic<int> counter{0};
    const int num_tasks = 10000;

    {
        ThreadPool pool(4);
        for (int i = 0; i < num_tasks; ++i) {
            pool.submit([&counter]() {
                counter.fetch_add(1, std::memory_order_relaxed);
            });
        }
        // Destroying pool block until all tasks complete
    }

    assert(counter.load() == num_tasks);
    std::cout << "test_no_tasks_lost_thread_pool passed.\n";
}

void test_safe_queue_producers() {
    std::cout << "Running test_safe_queue_producers...\n";
    SafeQueue<int> q;
    const int num_producers = 8;
    const int items_per_producer = 1000;
    const int total_items = num_producers * items_per_producer;

    std::vector<std::jthread> producers;
    for (int i = 0; i < num_producers; ++i) {
        producers.emplace_back([&q, i]() {
            int start_val = i * 1000;
            for (int val = start_val; val < start_val + 1000; ++val) {
                q.enqueue(val);
            }
        });
    }

    std::vector<int> drained_items;
    std::jthread consumer([&q, &drained_items]() {
        while (true) {
            auto val = q.dequeue();
            if (!val) {
                break;
            }
            drained_items.push_back(*val);
        }
    });

    // Wait for producers
    producers.clear();

    // Close queue
    q.close();

    // Wait for consumer
    consumer.join();

    assert(drained_items.size() == static_cast<size_t>(total_items));

    // Sort to verify no duplicates and sequential presence
    std::sort(drained_items.begin(), drained_items.end());
    for (int i = 0; i < total_items; ++i) {
        assert(drained_items[i] == i);
    }

    std::cout << "test_safe_queue_producers passed.\n";
}

int main() {
    test_no_fills_lost();
    test_no_tasks_lost_thread_pool();
    test_safe_queue_producers();
    std::cout << "All concurrent stress tests passed successfully!\n";
    return 0;
}
