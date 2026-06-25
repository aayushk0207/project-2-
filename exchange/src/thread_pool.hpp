#pragma once

#include "safe_queue.hpp"
#include <vector>
#include <thread>
#include <functional>
#include <atomic>
#include <iostream>
#include <exception>

class ThreadPool {
private:
    SafeQueue<std::function<void()>> task_queue_;
    std::vector<std::jthread>        workers_;
    std::atomic<uint64_t>            tasks_completed_{0};

    void workerLoop() {
        while (true) {
            auto task = task_queue_.dequeue();
            if (!task) {
                break;
            }
            try {
                (*task)();
            } catch (const std::exception& e) {
                std::cerr << "ThreadPool Exception in worker thread: " << e.what() << std::endl;
            } catch (...) {
                std::cerr << "ThreadPool Unknown exception in worker thread" << std::endl;
            }
            tasks_completed_.fetch_add(1, std::memory_order_relaxed);
        }
    }

public:
    explicit ThreadPool(size_t num_threads) {
        workers_.reserve(num_threads);
        for (size_t i = 0; i < num_threads; ++i) {
            workers_.emplace_back([this]() { workerLoop(); });
        }
    }

    ~ThreadPool() {
        task_queue_.close();
        // workers_ will join automatically on destruction because they are std::jthread
    }

    // Disable copy/move
    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;
    ThreadPool(ThreadPool&&) = delete;
    ThreadPool& operator=(ThreadPool&&) = delete;

    void submit(std::function<void()> task) {
        task_queue_.enqueue(std::move(task));
    }

    uint64_t tasks_completed() const {
        return tasks_completed_.load(std::memory_order_relaxed);
    }
};
