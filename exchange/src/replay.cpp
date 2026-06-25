#include "wal.hpp"
#include "order_book.hpp"
#include "protocol.hpp"
#include <iostream>
#include <string>
#include <vector>
#include <unordered_map>
#include <memory>
#include <fstream>
#include <iomanip>
#include <limits>

int main(int argc, char* argv[]) {
    if (argc < 2) {
        std::cerr << "Usage: " << argv[0] << " <log_path> [--symbol <symbol>] [--from <timestamp_us>] [--to <timestamp_us>]\n";
        return 1;
    }

    std::string log_path = argv[1];
    std::string filter_symbol = "";
    int64_t filter_from = 0;
    int64_t filter_to = std::numeric_limits<int64_t>::max();

    for (int i = 2; i < argc; ++i) {
        if (std::string(argv[i]) == "--symbol" && i + 1 < argc) {
            filter_symbol = argv[i + 1];
            i++;
        } else if (std::string(argv[i]) == "--from" && i + 1 < argc) {
            filter_from = std::stoll(argv[i + 1]);
            i++;
        } else if (std::string(argv[i]) == "--to" && i + 1 < argc) {
            filter_to = std::stoll(argv[i + 1]);
            i++;
        }
    }

    std::vector<std::string> files_to_replay;
    
    // Check path.3, path.2, path.1 in chronological order (oldest first)
    for (int suffix = 3; suffix >= 1; --suffix) {
        std::string p = log_path + "." + std::to_string(suffix);
        std::ifstream f(p, std::ios::binary);
        if (f.good()) {
            files_to_replay.push_back(p);
        }
    }
    
    // Check main log file
    {
        std::ifstream f(log_path, std::ios::binary);
        if (f.good()) {
            files_to_replay.push_back(log_path);
        }
    }

    if (files_to_replay.empty()) {
        std::cerr << "Error: Could not open any log files matching path: " << log_path << "\n";
        return 1;
    }

    uint64_t orders_replayed = 0;
    uint64_t fills_replayed = 0;
    uint64_t cancels_replayed = 0;

    std::unordered_map<std::string, std::unique_ptr<OrderBook>> books;
    std::unordered_map<std::string, double> symbol_vwap_sum;
    std::unordered_map<std::string, uint64_t> symbol_vwap_qty;

    size_t global_byte_offset = 0;

    for (const auto& file_path : files_to_replay) {
        std::ifstream file(file_path, std::ios::binary);
        if (!file.is_open()) {
            continue;
        }

        size_t file_byte_offset = 0;

        while (true) {
            EventHeader header;
            file.read(reinterpret_cast<char*>(&header), sizeof(header));
            if (file.gcount() == 0) {
                // EOF reached
                break;
            }
            if (file.gcount() < static_cast<std::streamsize>(sizeof(header))) {
                std::cout << "Log corrupted at byte offset " << (global_byte_offset + file_byte_offset) << "\n";
                return 1;
            }

            if (header.magic != 0xDEADBEEF) {
                std::cout << "Log corrupted at byte offset " << (global_byte_offset + file_byte_offset) << "\n";
                return 1;
            }

            std::vector<uint8_t> payload(header.payload_size);
            if (header.payload_size > 0) {
                file.read(reinterpret_cast<char*>(payload.data()), header.payload_size);
                if (file.gcount() < static_cast<std::streamsize>(header.payload_size)) {
                    std::cout << "Log corrupted at byte offset " << (global_byte_offset + file_byte_offset + sizeof(header)) << "\n";
                    return 1;
                }
            }

            // Apply timestamp filters
            if (header.timestamp_us >= filter_from && header.timestamp_us <= filter_to) {
                if (header.type == EventType::OrderSubmitted) {
                    WALOrderPayload p;
                    std::memcpy(&p, payload.data(), sizeof(p));
                    std::string symbol = get_symbol_string(p.symbol);

                    if (filter_symbol.empty() || symbol == filter_symbol) {
                        auto& book = books[symbol];
                        if (!book) {
                            book = std::make_unique<OrderBook>();
                        }

                        Order order{
                            .id = p.id,
                            .symbol = symbol,
                            .side = p.side == 0 ? Side::Buy : Side::Sell,
                            .price = p.price,
                            .qty = p.qty,
                            .remaining_qty = p.remaining_qty,
                            .submitted_at = std::chrono::steady_clock::time_point(std::chrono::nanoseconds(p.submitted_at_ticks)),
                            .dequeued_at = std::chrono::steady_clock::time_point(std::chrono::nanoseconds(p.dequeued_at_ticks)),
                            .order_type = static_cast<OrderType>(p.order_type),
                            .expires_at = {},
                            .session_ptr = {}
                        };

                        book->match(order);
                        orders_replayed++;
                    }
                } else if (header.type == EventType::OrderFilled) {
                    WALFillPayload p;
                    std::memcpy(&p, payload.data(), sizeof(p));
                    std::string symbol = get_symbol_string(p.symbol);

                    if (filter_symbol.empty() || symbol == filter_symbol) {
                        symbol_vwap_sum[symbol] += p.price * p.qty;
                        symbol_vwap_qty[symbol] += p.qty;
                        fills_replayed++;
                    }
                } else if (header.type == EventType::OrderCancelled) {
                    uint64_t order_id;
                    std::memcpy(&order_id, payload.data(), sizeof(order_id));

                    bool cancelled = false;
                    for (const auto& [symbol, book] : books) {
                        if (filter_symbol.empty() || symbol == filter_symbol) {
                            if (book->cancel(order_id)) {
                                cancelled = true;
                                break;
                            }
                        }
                    }
                    if (cancelled) {
                        cancels_replayed++;
                    }
                }
            }

            file_byte_offset += sizeof(header) + header.payload_size;
        }

        global_byte_offset += file_byte_offset;
    }

    std::cout << "=== Replay Summary ===\n";
    std::cout << "Total Orders Replayed:       " << orders_replayed << "\n";
    std::cout << "Total Fills Replayed:        " << fills_replayed << "\n";
    std::cout << "Total Cancellations Replayed: " << cancels_replayed << "\n\n";

    std::cout << "=== Final Book Depths ===\n";
    for (const auto& [symbol, book] : books) {
        if (filter_symbol.empty() || symbol == filter_symbol) {
            std::cout << "  " << std::left << std::setw(8) << symbol << ": " << book->depth() << " resting orders\n";
        }
    }

    std::cout << "\n=== Volume Weighted Average Price (VWAP) ===\n";
    for (const auto& [symbol, qty] : symbol_vwap_qty) {
        if (filter_symbol.empty() || symbol == filter_symbol) {
            double sum = symbol_vwap_sum[symbol];
            double vwap = qty > 0 ? sum / qty : 0.0;
            std::cout << "  " << std::left << std::setw(8) << symbol << ": " << std::fixed << std::setprecision(4) << vwap << " (Volume: " << qty << ")\n";
        }
    }

    return 0;
}
