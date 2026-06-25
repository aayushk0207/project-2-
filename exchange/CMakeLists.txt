cmake_minimum_required(VERSION 3.20)
project(exchange)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Enable warnings
if(MSVC)
    add_compile_options(/W4 /WX)
else()
    add_compile_options(-Wall -Wextra -Wpedantic -pthread)
endif()

# Fetch standalone Asio
include(FetchContent)
FetchContent_Declare(asio
    GIT_REPOSITORY https://github.com/chriskohlhoff/asio.git
    GIT_TAG master
)
FetchContent_MakeAvailable(asio)

# Main simulation/server executable
add_executable(exchange
    src/main.cpp
)
target_include_directories(exchange PRIVATE src ${asio_SOURCE_DIR}/include)
target_compile_definitions(exchange PRIVATE ASIO_STANDALONE)

# Client executable
add_executable(exchange_client
    src/client.cpp
)
target_include_directories(exchange_client PRIVATE src ${asio_SOURCE_DIR}/include)
target_compile_definitions(exchange_client PRIVATE ASIO_STANDALONE)

# Unit Tests
add_executable(test_safe_queue tests/test_safe_queue.cpp)
target_include_directories(test_safe_queue PRIVATE src)

add_executable(test_order_book tests/test_order_book.cpp)
target_include_directories(test_order_book PRIVATE src)

add_executable(test_thread_pool tests/test_thread_pool.cpp)
target_include_directories(test_thread_pool PRIVATE src)

# Concurrency Stress Tests
add_executable(test_concurrent tests/test_concurrent.cpp)
target_include_directories(test_concurrent PRIVATE src)

# Replay utility
add_executable(replay src/replay.cpp)
target_include_directories(replay PRIVATE src)

# Verification test
add_executable(verify_features tests/verify_features.cpp)
target_include_directories(verify_features PRIVATE src ${asio_SOURCE_DIR}/include)
target_compile_definitions(verify_features PRIVATE ASIO_STANDALONE)

# Win32 Link libraries for networking
if(WIN32)
    target_link_libraries(exchange PRIVATE ws2_32 mswsock)
    target_link_libraries(exchange_client PRIVATE ws2_32 mswsock)
    target_link_libraries(verify_features PRIVATE ws2_32 mswsock)
endif()

