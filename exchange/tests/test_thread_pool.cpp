#include "thread_pool.hpp"
#include <iostream>
#include <cassert>
#include <chrono>
#include <atomic>
#include <thread>
#include <stdexcept>

void test_basic_execution() {
    std::cout << "Running test_basic_execution...\n";
    ThreadPool pool(4);
    
    std::atomic<int> counter{0};
    const int num_tasks = 20;
    
    for (int i = 0; i < num_tasks; ++i) {
        pool.submit([&counter]() {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            counter.fetch_add(1, std::memory_order_relaxed);
        });
    }
    
    // Sleep to let them execute
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    
    assert(counter.load() == num_tasks);
    assert(pool.tasks_completed() == num_tasks);
    std::cout << "test_basic_execution passed.\n";
}

void test_exception_resilience() {
    std::cout << "Running test_exception_resilience...\n";
    ThreadPool pool(2);
    
    std::atomic<bool> run_after_exception{false};
    
    // Submit task that throws
    pool.submit([]() {
        throw std::runtime_error("Test exception!");
    });
    
    // Submit task that succeeds
    pool.submit([&run_after_exception]() {
        run_after_exception.store(true);
    });
    
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    
    assert(run_after_exception.load());
    assert(pool.tasks_completed() == 2);
    std::cout << "test_exception_resilience passed.\n";
}

int main() {
    test_basic_execution();
    test_exception_resilience();
    std::cout << "All ThreadPool tests passed successfully!\n";
    return 0;
}
