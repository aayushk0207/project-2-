#include "safe_queue.hpp"
#include <iostream>
#include <cassert>
#include <thread>
#include <vector>
#include <chrono>
#include <numeric>
#include <atomic>

void test_sequential() {
    std::cout << "Running test_sequential...\n";
    SafeQueue<int> q;
    q.enqueue(1);
    q.enqueue(2);
    q.enqueue(3);
    
    assert(q.size() == 3);
    
    auto v1 = q.dequeue();
    assert(v1.has_value() && *v1 == 1);
    
    auto v2 = q.dequeue();
    assert(v2.has_value() && *v2 == 2);
    
    auto v3 = q.dequeue();
    assert(v3.has_value() && *v3 == 3);
    
    assert(q.size() == 0);
    std::cout << "test_sequential passed.\n";
}

void test_close_behavior() {
    std::cout << "Running test_close_behavior...\n";
    SafeQueue<int> q;
    q.enqueue(10);
    q.enqueue(20);
    
    q.close();
    assert(q.is_closed());
    
    // Items should still be drainable after close
    auto v1 = q.dequeue();
    assert(v1.has_value() && *v1 == 10);
    
    auto v2 = q.dequeue();
    assert(v2.has_value() && *v2 == 20);
    
    // Now it is empty and closed, dequeue should return nullopt immediately
    auto start = std::chrono::steady_clock::now();
    auto v3 = q.dequeue();
    auto end = std::chrono::steady_clock::now();
    
    assert(!v3.has_value());
    // Dequeue should not block when closed and empty
    auto duration = std::chrono::duration_cast<std::chrono::milliseconds>(end - start).count();
    assert(duration < 100);
    
    std::cout << "test_close_behavior passed.\n";
}

void test_concurrent_producers_consumers() {
    std::cout << "Running test_concurrent_producers_consumers...\n";
    SafeQueue<int> q;
    const int num_producers = 4;
    const int num_consumers = 4;
    const int items_per_producer = 10000;
    
    std::atomic<int> items_consumed{0};
    std::atomic<long long> total_sum{0};
    
    std::vector<std::jthread> producers;
    std::vector<std::jthread> consumers;
    
    // Spawn consumers first (they will block waiting)
    for (int i = 0; i < num_consumers; ++i) {
        consumers.emplace_back([&q, &items_consumed, &total_sum]() {
            while (true) {
                auto val = q.dequeue();
                if (!val) {
                    break;
                }
                total_sum.fetch_add(*val, std::memory_order_relaxed);
                items_consumed.fetch_add(1, std::memory_order_relaxed);
            }
        });
    }
    
    // Spawn producers
    for (int i = 0; i < num_producers; ++i) {
        producers.emplace_back([&q, items_per_producer]() {
            for (int val = 1; val <= items_per_producer; ++val) {
                q.enqueue(val);
            }
        });
    }
    
    // Wait for producers to finish
    producers.clear();
    
    // Close the queue so consumers can exit once they drain it
    q.close();
    
    // Wait for consumers to finish
    consumers.clear();
    
    long long expected_sum = 0;
    for (int i = 0; i < num_producers; ++i) {
        // sum of 1 to items_per_producer
        expected_sum += static_cast<long long>(items_per_producer) * (items_per_producer + 1) / 2;
    }
    
    assert(items_consumed.load() == num_producers * items_per_producer);
    assert(total_sum.load() == expected_sum);
    
    std::cout << "test_concurrent_producers_consumers passed. Total items: " << items_consumed.load() << "\n";
}

int main() {
    test_sequential();
    test_close_behavior();
    test_concurrent_producers_consumers();
    std::cout << "All SafeQueue tests passed successfully!\n";
    return 0;
}
