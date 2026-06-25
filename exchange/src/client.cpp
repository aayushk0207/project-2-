#include "protocol.hpp"
#include <asio.hpp>
#include <iostream>
#include <string>
#include <vector>
#include <cstring>

using asio::ip::tcp;

void print_depth(const DepthRspMsg& rsp) {
    std::cout << "--- Depth Response for " << get_symbol_string(rsp.symbol) << " ---\n"
              << "  Bid Levels:    " << rsp.bid_levels << "\n"
              << "  Ask Levels:    " << rsp.ask_levels << "\n"
              << "  Total Bid Qty: " << rsp.total_bid_qty << "\n"
              << "  Total Ask Qty: " << rsp.total_ask_qty << "\n"
              << "  Best Bid:      " << rsp.best_bid << "\n"
              << "  Best Ask:      " << rsp.best_ask << "\n"
              << "---------------------------------\n";
}

int main() {
    try {
        asio::io_context io_ctx;
        tcp::resolver resolver(io_ctx);
        auto endpoints = resolver.resolve("127.0.0.1", "9001");
        tcp::socket socket(io_ctx);
        asio::connect(socket, endpoints);
        std::cout << "Connected to Gateway Server on 127.0.0.1:9001\n\n";

        // 1. Send QueryDepthMsg for "AAPL" and print the response
        std::cout << "Sending QueryDepthMsg for AAPL...\n";
        QueryDepthMsg q_msg;
        std::memset(q_msg.symbol, 0, 8);
        std::memcpy(q_msg.symbol, "AAPL", 4);
        asio::write(socket, asio::buffer(&q_msg, sizeof(q_msg)));

        // Read DepthRspMsg
        DepthRspMsg q_rsp;
        asio::read(socket, asio::buffer(&q_rsp, sizeof(q_rsp)));
        print_depth(q_rsp);

        // 2. Send 5 buy NewOrderMsgs for "AAPL" at prices 149.00 to 149.80 in 0.20 increments, qty 100 each. Print each AckMsg.
        std::cout << "\nSending 5 Buy orders for AAPL...\n";
        std::vector<uint64_t> exchange_order_ids;
        for (int i = 0; i < 5; ++i) {
            double price = 149.00 + i * 0.20;
            NewOrderMsg order;
            order.client_order_id = 1000 + i;
            std::memset(order.symbol, 0, 8);
            std::memcpy(order.symbol, "AAPL", 4);
            order.side = 0; // Buy
            order.price = price;
            order.qty = 100;

            asio::write(socket, asio::buffer(&order, sizeof(order)));

            // Read Ack
            AckMsg ack;
            asio::read(socket, asio::buffer(&ack, sizeof(ack)));
            std::cout << "Received Ack: ClientID=" << ack.client_order_id 
                      << ", ExchangeID=" << ack.exchange_order_id << "\n";
            exchange_order_ids.push_back(ack.exchange_order_id);
        }

        // 3. Send 3 sell NewOrderMsgs for "AAPL" at price 148.50 (will cross and fill against the resting buys). Print each AckMsg and any FillMsgs received.
        std::cout << "\nSending 3 Sell orders crossing the spread at 148.50...\n";
        for (int i = 0; i < 3; ++i) {
            NewOrderMsg order;
            order.client_order_id = 2000 + i;
            std::memset(order.symbol, 0, 8);
            std::memcpy(order.symbol, "AAPL", 4);
            order.side = 1; // Sell
            order.price = 148.50;
            order.qty = 100;

            asio::write(socket, asio::buffer(&order, sizeof(order)));

            // Read Ack
            AckMsg ack;
            asio::read(socket, asio::buffer(&ack, sizeof(ack)));
            std::cout << "Received Ack: ClientID=" << ack.client_order_id 
                      << ", ExchangeID=" << ack.exchange_order_id << "\n";

            // Since it crosses and matches resting buys, we expect a FillMsg
            FillMsg fill;
            asio::read(socket, asio::buffer(&fill, sizeof(fill)));
            std::cout << "Received Fill: ExchangeID=" << fill.exchange_order_id 
                      << ", Price=" << fill.fill_price 
                      << ", Qty=" << fill.fill_qty 
                      << ", RemainingQty=" << fill.remaining_qty << "\n";
        }

        // 4. Send a QueryDepthMsg for "AAPL" again and print the updated depth
        std::cout << "\nSending QueryDepthMsg for AAPL after matches...\n";
        asio::write(socket, asio::buffer(&q_msg, sizeof(q_msg)));
        asio::read(socket, asio::buffer(&q_rsp, sizeof(q_rsp)));
        print_depth(q_rsp);

        // 5. Take the exchange order ID from one of the remaining resting buys and send a CancelOrderMsg. Print the CancelAckMsg.
        // Remaining resting buys are:
        // - AAPL buy at 149.20 (ExchangeID is exchange_order_ids[1])
        // - AAPL buy at 149.00 (ExchangeID is exchange_order_ids[0])
        // Let's cancel the buy at 149.20.
        if (exchange_order_ids.size() > 1) {
            uint64_t cancel_target_id = exchange_order_ids[1]; 
            std::cout << "\nSending CancelOrderMsg for resting order ID " << cancel_target_id << "...\n";
            CancelOrderMsg c_msg;
            c_msg.order_id = cancel_target_id;
            asio::write(socket, asio::buffer(&c_msg, sizeof(c_msg)));

            // Read CancelAckMsg
            CancelAckMsg c_ack;
            asio::read(socket, asio::buffer(&c_ack, sizeof(c_ack)));
            std::cout << "Received CancelAck: Cancelled OrderID=" << c_ack.order_id << "\n";
        }

        // 6. Query Depth one last time to verify cancellation reflected
        std::cout << "\nSending final QueryDepthMsg for AAPL to verify cancellation...\n";
        asio::write(socket, asio::buffer(&q_msg, sizeof(q_msg)));
        asio::read(socket, asio::buffer(&q_rsp, sizeof(q_rsp)));
        print_depth(q_rsp);

    } catch (std::exception& e) {
        std::cerr << "Client Error: " << e.what() << "\n";
    }

    return 0;
}
