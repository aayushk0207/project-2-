#pragma once

#include "order_book.hpp"
#include <unordered_map>
#include <string>
#include <shared_mutex>
#include <memory>
#include <stdexcept>

class BookRegistry {
private:
    std::unordered_map<std::string, std::unique_ptr<OrderBook>> books_;
    std::shared_mutex registry_mtx_;

public:
    BookRegistry() = default;

    // Disable copy/move
    BookRegistry(const BookRegistry&) = delete;
    BookRegistry& operator=(const BookRegistry&) = delete;
    BookRegistry(BookRegistry&&) = delete;
    BookRegistry& operator=(BookRegistry&&) = delete;

    void registerSymbol(const std::string& symbol) {
        std::unique_lock<std::shared_mutex> lock(registry_mtx_);
        // If symbol already registered, don't overwrite
        if (books_.find(symbol) == books_.end()) {
            books_[symbol] = std::make_unique<OrderBook>();
        }
    }

    OrderBook& getBook(const std::string& symbol) {
        std::shared_lock<std::shared_mutex> lock(registry_mtx_);
        auto it = books_.find(symbol);
        if (it == books_.end()) {
            throw std::runtime_error("Unknown symbol: " + symbol);
        }
        return *(it->second);
    }
};
