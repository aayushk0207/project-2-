#pragma once

#include "book_registry.hpp"
#include "trade_feed.hpp"
#include <chrono>
#include <thread>
#include <vector>
#include <string>
#include <iostream>
#include <iomanip>
#include <algorithm>
#include <sstream>

class BookDisplay {
private:
    BookRegistry& registry_;
    TradeFeed&    feed_;
    std::vector<std::string> symbols_;
    std::jthread display_thread_;

    void displayLoop(std::stop_token st) {
        while (!st.stop_requested()) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
            if (st.stop_requested()) {
                break;
            }
            
            // Clear screen
            std::cout << "\033[2J\033[H" << std::flush;
            
            for (const auto& symbol : symbols_) {
                printBook(symbol);
            }
        }
    }

    void printBook(const std::string& symbol) {
        try {
            const auto& book = registry_.getBook(symbol);
            auto snapshot = book.getTopLevels(5);
            
            double last = feed_.get_last_price(symbol);
            uint64_t fills = feed_.get_fill_count(symbol);
            uint64_t vol = feed_.get_volume(symbol);

            std::cout << std::left << std::setw(24) << symbol 
                      << "[last: " << std::fixed << std::setprecision(2) << last 
                      << " | fills: " << format_with_commas(fills) 
                      << " | vol: " << format_with_commas(vol) << "]\n";
            std::cout << "  BIDS                    ASKS\n";

            size_t levels = std::max(snapshot.bids.size(), snapshot.asks.size());
            for (size_t i = 0; i < levels; ++i) {
                std::string bid_str = "";
                if (i < snapshot.bids.size()) {
                    const auto& bid = snapshot.bids[i];
                    bid_str = format_level(bid.price, bid.total_qty, bid.order_count);
                }
                std::string ask_str = "";
                if (i < snapshot.asks.size()) {
                    const auto& ask = snapshot.asks[i];
                    ask_str = format_level(ask.price, ask.total_qty, ask.order_count);
                }
                std::cout << "  " << std::left << std::setw(22) << bid_str << "  " << ask_str << "\n";
            }
            std::cout << "\n";
        } catch (...) {}
    }

    std::string format_level(double price, uint32_t qty, uint32_t count) {
        std::stringstream ss;
        ss << std::fixed << std::setprecision(2) << price 
           << "  x " << std::right << std::setw(4) << qty 
           << "  (" << count << ")";
        return ss.str();
    }

    std::string format_with_commas(uint64_t val) {
        std::string s = std::to_string(val);
        int insertPosition = s.length() - 3;
        while (insertPosition > 0) {
            s.insert(insertPosition, ",");
            insertPosition -= 3;
        }
        return s;
    }

public:
    BookDisplay(BookRegistry& registry, TradeFeed& feed, std::vector<std::string> symbols)
        : registry_(registry), feed_(feed), symbols_(std::move(symbols)) {
        display_thread_ = std::jthread([this](std::stop_token st) { displayLoop(st); });
    }
};
