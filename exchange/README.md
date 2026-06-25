# Multithreaded C++20 Stock Exchange Simulation

This project is a high-performance, low-latency, multithreaded stock exchange matching engine and TCP gateway simulation built in modern C++20. It couples a thread-safe task queue and thread pool with an order book matching engine, demonstrating asynchronous networking, scheduling, lock contention, and queueing latency behavior. The project uses standalone header-only Asio for its network layer, enabling real-world clients to connect and interact with the exchange.

---

## Component Architecture

- **`SafeQueue`**: A thread-safe, lock-based FIFO queue template using `std::mutex` and `std::condition_variable`. It acts as the pipeline for tasks and trades, ensuring that producer threads (network sessions or simulation clients) can enqueue data without data races, and worker threads can block efficiently until work is ready.
- **`ThreadPool`**: A fixed-size task executor managing modern cooperative `std::jthread` workers. Workers continuously drain tasks from `SafeQueue<std::function<void()>>`, catch and log unhandled task exceptions to ensure worker resilience, and atomically count total completed tasks.
- **`OrderBook`**: The core domain engine matching bids (price-descending) and asks (price-ascending) with price-time priority. It supports partial fills across multiple price levels, per-symbol mutex locks, and an `unordered_map` index for O(1) order location mapping to support thread-safe order cancellation.
- **`BookRegistry`**: A registry managing symbol-to-book mapping. It uses `std::shared_mutex` to allow lock-free concurrent lookups (`std::shared_lock`) by multiple worker threads while restricting symbol registration.
- **`TradeFeed`**: A single-threaded consumer that processes filled matches, tracks volume metrics, and computes queue and matching latencies, sorting them into microsecond-resolution histogram buckets.
- **`GatewayServer`**: An asynchronous TCP server accepting socket connections on port 9001. It runs the asynchronous network loop on a dedicated thread, ensuring that network operations never block matching engine performance.
- **`WAL` (Write-Ahead Log)**: An append-only binary persistence engine. It records order submissions, match fills, and cancellation events safely across threads. It includes a built-in log rotation mechanism that splits files at 100MB and preserves up to 3 historical logs (`.1`, `.2`, `.3`).

---

## Build and Run Instructions

### Prerequisites
- GCC 13.1.0 or any C++20 compliant compiler.
- Git (to download standalone Asio dependency).
- CMake 3.20 or newer (if building with CMake).

### Building and Running via CMake
```bash
mkdir build && cd build
cmake .. -DCMAKE_BUILD_TYPE=Release
cmake --build . --config Release
./exchange          # Runs the latency/throughput benchmark
./exchange --server # Starts the TCP gateway server on port 9001
./exchange_client   # Runs the TCP gateway client demo
./replay exchange.log # Replays the WAL to reconstruct book state
./test_safe_queue   # Runs SafeQueue unit tests
./test_order_book   # Runs OrderBook unit tests
./test_thread_pool  # Runs ThreadPool unit tests
./test_concurrent   # Runs concurrent stress tests
```

### Alternative Compilation (Direct g++ Compilation)
If CMake is not installed, you can compile directly using `g++` (Winsock linkage flags `-lws2_32 -lmswsock` are required on Windows):
```bash
# 1. Compile simulation/server executable
g++ -std=c++20 -O3 -Wall -Wextra -Wpedantic -Isrc -Iasio-repo/include -DASIO_STANDALONE src/main.cpp -o exchange.exe -lws2_32 -lmswsock

# 2. Compile standalone test client
g++ -std=c++20 -O3 -Wall -Wextra -Wpedantic -Isrc -Iasio-repo/include -DASIO_STANDALONE src/client.cpp -o exchange_client.exe -lws2_32 -lmswsock

# 3. Compile WAL replay utility
g++ -std=c++20 -O3 -Wall -Wextra -Wpedantic -Isrc src/replay.cpp -o replay.exe

# 4. Compile unit and concurrent tests
g++ -std=c++20 -O3 -Wall -Wextra -Wpedantic -Isrc tests/test_safe_queue.cpp -o test_safe_queue.exe
g++ -std=c++20 -O3 -Wall -Wextra -Wpedantic -Isrc tests/test_order_book.cpp -o test_order_book.exe
g++ -std=c++20 -O3 -Wall -Wextra -Wpedantic -Isrc tests/test_thread_pool.exe -o test_thread_pool.exe
g++ -std=c++20 -O3 -Wall -Wextra -Wpedantic -Isrc tests/test_concurrent.cpp -o test_concurrent.exe
```

---

## Write-Ahead Logging & Replay

The WAL persists every critical state-changing event as it occurs:
- **`OrderSubmitted`**: Persists the order ID, symbol, side, price, quantity, and timestamps.
- **`OrderFilled`**: Persists aggressive/passive order IDs, fill price, quantity, and latency stats.
- **`OrderCancelled`**: Persists the cancelled order ID.

Events are serialized into a packed binary format prefixed by a magic header (`0xDEADBEEF`) for corruption checks. The server flushes pending records on clean console command shut down (`stop`, `quit`, or `exit`) or signal reception (`SIGINT`).

### Replay Usage
The `replay` tool scans logs, processes them chronologically (loading `.3`, `.2`, `.1`, and `.log` in order), and reconstructs the book's exact resting state:
```bash
# Replay full history
./replay exchange.log

# Filter by symbol
./replay exchange.log --symbol AAPL

# Filter by time range (in microseconds since epoch)
./replay exchange.log --from 1719280000000000 --to 1719290000000000
```

---

## Benchmark Results

Below are the actual benchmark results collected on a 12-core hardware thread configuration running for 5 seconds per phase.

### Latency and Throughput Comparison

| Metric | Phase 1 (1 Symbol) | Phase 2 (8 Symbols) | Delta / Explanation |
| :--- | :---: | :---: | :--- |
| **Total Fills** | 438,274 | 277,022 | 1-Symbol has more overlaps, creating more matches. |
| **Completed Tasks** | 560,666 | 355,255 | Thread pools are drained upon benchmark completion. |
| **Actual Time** | 5.01s | 5.01s | Synchronized duration. |
| **Throughput (Fills/sec)**| 87,530.64 | 55,274.13 | Fills generated per second. |

### Latency Dissection (Queue Latency vs. Match Latency)

| Phase | Mean Queue Latency | Mean Match Latency | Match Latency (<100us) | Match Latency (>1ms) |
| :--- | :---: | :---: | :---: | :---: |
| **1 Symbol** | 2,012,249.91 us (2.01s) | 92.42 us | 299,372 fills | 1,507 fills |
| **8 Symbols** | 108.32 us | 6.96 us | 276,171 fills | 10 fills |

### Benchmark Analysis
- **High Queue Latency in Phase 1**: With a single symbol, all worker threads must acquire the same order book mutex. This locks out workers and serializes matching operations. Because workers are blocked on the matching engine, they dequeue tasks slowly. The task queue backs up, creating a queuing delay of **~2 seconds** before an order is even dequeued.
- **Fast Match Latency in Both Phases**: Once an order is dequeued, the actual matching algorithm inside `OrderBook::match()` is extremely fast, taking only **92 microseconds** under heavy contention (1 Symbol) and dropping to **6.96 microseconds** under parallel execution (8 Symbols).

---

## Core Design Decisions

- **`std::condition_variable` over Spinning**: Using condition variables suspends threads when the queue is empty, freeing CPU cores for client submission and keeping power/host overhead low compared to CPU-intensive spinlocks.
- **Per-Symbol Locks over Global Lock**: Isolating mutexes to individual order books allows matching tasks on independent symbols (e.g. AAPL vs. TSLA) to execute concurrently on separate CPU cores without serializing.
- **Fills Returned from `match()`**: Returning fills as a vector instead of publishing inside the book lock keeps the critical section small, allowing the mutex to be released immediately.
- **`std::jthread` over `std::thread`**: jthreads support cooperative cancellation via stop tokens and join automatically on destruction, eliminating manual join boilerplates and thread leaks.

---

## Limitations and Future Extensions

- **`std::function` Allocation Overhead**: `std::function` can allocate dynamic memory if the lambda closure is large. Wrapping tasks in a custom templated task structure would eliminate this dynamic allocation overhead.
- **`cancel()` Queue Scan**: Currently, `cancel()` does a linear $O(N)$ scan at a price level's queue to remove an order. A double-linked list with queue iterators stored in `order_index_` would enable true $O(1)$ order cancellations.
- **Network I/O Gateway**: Adding TCP capabilities using standalone Asio turns the internal simulation driver into a real-world server capable of handling live client trades.
