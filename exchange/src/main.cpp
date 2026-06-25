#include "simulation.hpp"
#include "gateway_server.hpp"
#include "wal.hpp"
#include "expiry_manager.hpp"
#include "book_display.hpp"
#include <iostream>
#include <chrono>
#include <string>
#include <csignal>

int main(int argc, char* argv[]) {
    if (argc > 1 && std::string(argv[1]) == "--server") {
        std::string log_path = "exchange.log";
        for (int i = 1; i < argc; ++i) {
            if (std::string(argv[i]) == "--log" && i + 1 < argc) {
                log_path = argv[i + 1];
                break;
            }
        }

        BookRegistry registry;
        ThreadPool pool(std::thread::hardware_concurrency());
        WAL wal(log_path);
        TradeFeed feed(wal);
        ExpiryManager expiry_manager(registry, feed);
        GatewayServer server(9001, registry, pool, feed, wal, expiry_manager);
        
        server.start();

        std::vector<std::string> symbols = {"AAPL", "TSLA", "GOOG", "AMZN", "MSFT", "META", "NVDA", "AMD"};
        BookDisplay display(registry, feed, symbols);

        // Use a signal_set to wait for ctrl-c on a background thread
        asio::io_context signal_io_ctx;
        asio::signal_set signals(signal_io_ctx, SIGINT, SIGTERM);
        signals.async_wait([&server, &signal_io_ctx, &wal](std::error_code, int) {
            std::cout << "\nStopping Gateway Server via signal...\n";
            server.stop();
            wal.flush();
            signal_io_ctx.stop();
        });

        std::jthread signal_thread([&signal_io_ctx]() {
            signal_io_ctx.run();
        });

        // Block on stdin so we can cleanly shutdown via "stop" command
        std::string line;
        while (std::getline(std::cin, line)) {
            if (line == "exit" || line == "quit" || line == "stop") {
                std::cout << "\nStopping Gateway Server via console command...\n";
                server.stop();
                break;
            }
        }
        
        signal_io_ctx.stop();
        wal.flush();
        std::cout << "Server shutdown complete.\n";
        return 0;
    }

    std::cout << "========================================================\n";
    std::cout << "      MULTITHREADED STOCK EXCHANGE SIMULATION BENCHMARK\n";
    std::cout << "========================================================\n\n";

    size_t num_workers = std::thread::hardware_concurrency();
    size_t num_clients = 4;
    std::chrono::seconds run_duration(5);

    std::cout << "Hardware Concurrency: " << num_workers << " cores\n";
    std::cout << "Client Threads:       " << num_clients << "\n";
    std::cout << "Run Duration:         " << run_duration.count() << " seconds per phase\n\n";

    // Phase 1: 1 Symbol (High lock contention)
    std::cout << "[PHASE 1] Running simulation with 1 symbol...\n";
    auto start_1 = std::chrono::high_resolution_clock::now();
    uint64_t fills_1 = 0;
    {
        Simulation sim(num_workers, 1);
        sim.run(num_clients, run_duration);
        auto end_1 = std::chrono::high_resolution_clock::now();
        std::chrono::duration<double> diff_1 = end_1 - start_1;
        
        std::cout << "Phase 1 Results:\n";
        sim.print_results();
        fills_1 = sim.get_total_fills();
        double throughput = fills_1 / diff_1.count();
        std::cout << "  Actual Time:       " << diff_1.count() << " seconds\n";
        std::cout << "  Throughput:        " << throughput << " fills/sec\n\n";
    }

    // Phase 2: 8 Symbols (Low lock contention, high parallelism)
    std::cout << "[PHASE 2] Running simulation with 8 symbols...\n";
    auto start_2 = std::chrono::high_resolution_clock::now();
    uint64_t fills_2 = 0;
    {
        Simulation sim(num_workers, 8);
        sim.run(num_clients, run_duration);
        auto end_2 = std::chrono::high_resolution_clock::now();
        std::chrono::duration<double> diff_2 = end_2 - start_2;

        std::cout << "Phase 2 Results:\n";
        sim.print_results();
        fills_2 = sim.get_total_fills();
        double throughput = fills_2 / diff_2.count();
        std::cout << "  Actual Time:       " << diff_2.count() << " seconds\n";
        std::cout << "  Throughput:        " << throughput << " fills/sec\n\n";
    }

    std::cout << "========================================================\n";
    std::cout << "Summary comparison:\n";
    std::cout << "  1-Symbol Fills:    " << fills_1 << "\n";
    std::cout << "  8-Symbol Fills:    " << fills_2 << "\n";
    if (fills_1 > 0) {
        double ratio = static_cast<double>(fills_2) / fills_1;
        std::cout << "  8-Symbol is " << ratio << "x faster/more productive than 1-Symbol\n";
    }
    std::cout << "========================================================\n";

    return 0;
}
