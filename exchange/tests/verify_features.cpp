#include "protocol.hpp"
#include <asio.hpp>
#include <iostream>
#include <cassert>
#include <thread>
#include <vector>
#include <cstring>

using asio::ip::tcp;

RspType read_type(tcp::socket& socket) {
    uint8_t type_byte;
    asio::read(socket, asio::buffer(&type_byte, 1));
    return static_cast<RspType>(type_byte);
}

template<typename T>
T read_body(tcp::socket& socket) {
    T msg;
    asio::read(socket, asio::buffer(reinterpret_cast<char*>(&msg) + 1, sizeof(T) - 1));
    return msg;
}

void verify_market_orders(tcp::socket& socket_buyer, asio::io_context& io_ctx) {
    std::cout << "--- Testing Feature 1: Market Orders ---\n";
    
    // Connect seller socket
    tcp::socket socket_seller(io_ctx);
    tcp::resolver resolver(io_ctx);
    asio::connect(socket_seller, resolver.resolve("127.0.0.1", "9001"));
    
    // Place resting ask orders first
    // Limit sell of 300 AAPL at 150.00
    NewOrderMsg sell;
    sell.client_order_id = 7001;
    std::memset(sell.symbol, 0, 8);
    std::memcpy(sell.symbol, "AAPL", 4);
    sell.side = 1; // Sell
    sell.price = 150.00;
    sell.qty = 300;
    sell.order_type = 0; // Limit
    sell.ttl_seconds = 0;
    
    asio::write(socket_seller, asio::buffer(&sell, sizeof(sell)));
    auto type1 = read_type(socket_seller);
    assert(type1 == RspType::Ack && "Expected Ack for limit sell");
    auto ack1 = read_body<AckMsg>(socket_seller);
    (void)ack1;
    
    // Now send market buy of 500 AAPL from buyer socket
    NewOrderMsg buy;
    buy.client_order_id = 7002;
    std::memset(buy.symbol, 0, 8);
    std::memcpy(buy.symbol, "AAPL", 4);
    buy.side = 0; // Buy
    buy.price = 0.0; // Market order has no price limit
    buy.qty = 500;
    buy.order_type = 1; // Market
    buy.ttl_seconds = 0;

    asio::write(socket_buyer, asio::buffer(&buy, sizeof(buy)));
    auto type2 = read_type(socket_buyer);
    assert(type2 == RspType::Ack && "Expected Ack for market buy");
    auto ack2 = read_body<AckMsg>(socket_buyer);
    (void)ack2;

    // We expect a FillMsg of 300 for the market buy order on buyer socket
    auto type3 = read_type(socket_buyer);
    assert(type3 == RspType::Fill && "Expected Fill for market buy");
    auto fill3 = read_body<FillMsg>(socket_buyer);
    assert(fill3.fill_qty == 300 && "Expected fill qty to be 300");
    assert(fill3.remaining_qty == 200 && "Expected remaining qty to be 200");
    
    // We expect a MarketOrderExpiredMsg with unfilled_qty = 200 on buyer socket
    auto type4 = read_type(socket_buyer);
    assert(type4 == RspType::MarketExpired && "Expected MarketExpired");
    auto exp4 = read_body<MarketOrderExpiredMsg>(socket_buyer);
    assert(exp4.unfilled_qty == 200 && "Expected unfilled_qty to be 200");

    // We also verify that the seller socket received the fill for 300 resting order
    auto type_sell = read_type(socket_seller);
    assert(type_sell == RspType::Fill && "Expected Fill for sell order");
    auto fill_sell = read_body<FillMsg>(socket_seller);
    assert(fill_sell.fill_qty == 300);
    assert(fill_sell.remaining_qty == 0);

    std::cout << "Feature 1 (Market Orders) verified successfully.\n\n";
}

void verify_order_expiry(tcp::socket& socket) {
    std::cout << "--- Testing Feature 2: Order Expiry (GTT) ---\n";
    // Query depth first to verify start state
    QueryDepthMsg q1;
    std::memset(q1.symbol, 0, 8);
    std::memcpy(q1.symbol, "AAPL", 4);
    asio::write(socket, asio::buffer(&q1, sizeof(q1)));
    auto type_d1 = read_type(socket);
    assert(type_d1 == RspType::DepthRsp);
    auto d1 = read_body<DepthRspMsg>(socket);
    uint32_t initial_bids = d1.bid_levels;

    // Send a limit buy with ttl_seconds=3
    NewOrderMsg buy;
    buy.client_order_id = 8001;
    std::memset(buy.symbol, 0, 8);
    std::memcpy(buy.symbol, "AAPL", 4);
    buy.side = 0; // Buy
    buy.price = 140.00;
    buy.qty = 100;
    buy.order_type = 0; // Limit
    buy.ttl_seconds = 3;

    asio::write(socket, asio::buffer(&buy, sizeof(buy)));
    auto type_r1 = read_type(socket);
    assert(type_r1 == RspType::Ack && "Expected Ack");
    auto ack_r1 = read_body<AckMsg>(socket);
    (void)ack_r1;

    // Immediately query depth, should be visible
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    asio::write(socket, asio::buffer(&q1, sizeof(q1)));
    auto type_d2 = read_type(socket);
    assert(type_d2 == RspType::DepthRsp);
    auto d2 = read_body<DepthRspMsg>(socket);
    assert(d2.bid_levels == initial_bids + 1 && "Expected level count to increase");

    // Wait 4 seconds (ttl is 3 seconds)
    std::cout << "Waiting 4 seconds for order to expire...\n";
    std::this_thread::sleep_for(std::chrono::seconds(4));

    // Query depth again, should have disappeared
    asio::write(socket, asio::buffer(&q1, sizeof(q1)));
    auto type_d3 = read_type(socket);
    assert(type_d3 == RspType::DepthRsp);
    auto d3 = read_body<DepthRspMsg>(socket);
    assert(d3.bid_levels == initial_bids && "Expected order to disappear from book depth");
    std::cout << "Feature 2 (Order Expiry) verified successfully.\n\n";
}

void verify_risk_qty(tcp::socket& socket) {
    std::cout << "--- Testing Feature 3: Risk - Quantity Check ---\n";
    NewOrderMsg buy;
    buy.client_order_id = 9001;
    std::memset(buy.symbol, 0, 8);
    std::memcpy(buy.symbol, "AAPL", 4);
    buy.side = 0; // Buy
    buy.price = 100.00;
    buy.qty = 999999; // Exceeds max_order_qty (10000)
    buy.order_type = 0; // Limit
    buy.ttl_seconds = 0;

    asio::write(socket, asio::buffer(&buy, sizeof(buy)));
    auto type1 = read_type(socket);
    assert(type1 == RspType::Error && "Expected ErrorMsg");
    auto err1 = read_body<ErrorMsg>(socket);
    assert(err1.reason == 3 && "Expected reason code 3 (Qty too large)");
    std::cout << "Feature 3 (Qty check) verified successfully.\n\n";
}

void verify_risk_value(tcp::socket& socket) {
    std::cout << "--- Testing Feature 3: Risk - Value Check ---\n";
    NewOrderMsg buy;
    buy.client_order_id = 9002;
    std::memset(buy.symbol, 0, 8);
    std::memcpy(buy.symbol, "AAPL", 4);
    buy.side = 0; // Buy
    buy.price = 200.00;
    buy.qty = 6000; // 200 * 6000 = 1,200,000 > max_order_value (1,000,000)
    buy.order_type = 0; // Limit
    buy.ttl_seconds = 0;

    asio::write(socket, asio::buffer(&buy, sizeof(buy)));
    auto type1 = read_type(socket);
    assert(type1 == RspType::Error && "Expected ErrorMsg");
    auto err1 = read_body<ErrorMsg>(socket);
    assert(err1.reason == 4 && "Expected reason code 4 (Value too large)");
    std::cout << "Feature 3 (Value check) verified successfully.\n\n";
}

void verify_risk_open_orders(asio::io_context& io_ctx) {
    std::cout << "--- Testing Feature 3: Risk - Max Open Orders ---\n";
    
    // Connect client 1
    tcp::socket socket1(io_ctx);
    tcp::resolver resolver(io_ctx);
    asio::connect(socket1, resolver.resolve("127.0.0.1", "9001"));
    
    // Submit 50 resting buy orders
    std::cout << "Submitting 50 resting orders on client 1...\n";
    for (int i = 0; i < 50; ++i) {
        NewOrderMsg buy;
        buy.client_order_id = 5000 + i;
        std::memset(buy.symbol, 0, 8);
        std::memcpy(buy.symbol, "AAPL", 4);
        buy.side = 0; // Buy
        buy.price = 10.00 + i * 0.01;
        buy.qty = 10;
        buy.order_type = 0; // Limit
        buy.ttl_seconds = 0;
        
        asio::write(socket1, asio::buffer(&buy, sizeof(buy)));
        auto type = read_type(socket1);
        assert(type == RspType::Ack && "Expected Ack");
        auto ack = read_body<AckMsg>(socket1);
        (void)ack;
    }

    // Submit 51st order, should be rejected with reason 5
    std::cout << "Submitting 51st order (should be rejected)...\n";
    NewOrderMsg buy51;
    buy51.client_order_id = 5051;
    std::memset(buy51.symbol, 0, 8);
    std::memcpy(buy51.symbol, "AAPL", 4);
    buy51.side = 0; // Buy
    buy51.price = 1.00;
    buy51.qty = 10;
    buy51.order_type = 0; // Limit
    buy51.ttl_seconds = 0;
    asio::write(socket1, asio::buffer(&buy51, sizeof(buy51)));
    auto type_rej = read_type(socket1);
    assert(type_rej == RspType::Error && "Expected ErrorMsg");
    auto err_rej = read_body<ErrorMsg>(socket1);
    assert(err_rej.reason == 5 && "Expected reason code 5 (Too many open orders)");
    
    // Connect client 2 simultaneously
    std::cout << "Connecting client 2 (verifying risk limit is per-session)...\n";
    tcp::socket socket2(io_ctx);
    asio::connect(socket2, resolver.resolve("127.0.0.1", "9001"));
    
    // Submit an order on client 2, should succeed (since it is a separate session)
    NewOrderMsg buy_c2;
    buy_c2.client_order_id = 6001;
    std::memset(buy_c2.symbol, 0, 8);
    std::memcpy(buy_c2.symbol, "AAPL", 4);
    buy_c2.side = 0; // Buy
    buy_c2.price = 1.00;
    buy_c2.qty = 10;
    buy_c2.order_type = 0; // Limit
    buy_c2.ttl_seconds = 0;
    asio::write(socket2, asio::buffer(&buy_c2, sizeof(buy_c2)));
    auto type_c2 = read_type(socket2);
    assert(type_c2 == RspType::Ack && "Expected Ack on client 2");
    auto ack_c2 = read_body<AckMsg>(socket2);
    (void)ack_c2;
    
    std::cout << "Feature 3 (Max Open Orders) verified successfully.\n\n";
}

int main() {
    try {
        asio::io_context io_ctx;
        tcp::resolver resolver(io_ctx);
        tcp::socket socket(io_ctx);
        asio::connect(socket, resolver.resolve("127.0.0.1", "9001"));

        verify_market_orders(socket, io_ctx);
        verify_order_expiry(socket);
        verify_risk_qty(socket);
        verify_risk_value(socket);
        
        socket.close();
        
        verify_risk_open_orders(io_ctx);

        std::cout << "ALL VERIFICATION CHECKS PASSED SUCCESSFULLY!\n";
    } catch (std::exception& e) {
        std::cerr << "Verification failed with exception: " << e.what() << std::endl;
        return 1;
    }
    return 0;
}
