#pragma once

#include <cstdint>
#include <string>
#include <cstring>

#pragma pack(push, 1)

enum class MsgType : uint8_t {
    NewOrder    = 0x01,
    CancelOrder = 0x02,
    QueryDepth  = 0x03
};

struct NewOrderMsg {
    MsgType  type = MsgType::NewOrder;
    uint64_t client_order_id;  // client-assigned, echoed back in fills
    char     symbol[8];        // null-padded, e.g. "AAPL\0\0\0\0"
    uint8_t  side;             // 0 = buy, 1 = sell
    double   price;
    uint32_t qty;
    uint8_t  order_type;       // 0 = limit, 1 = market
    uint32_t ttl_seconds;      // 0 = no expiry (GTC), >0 = cancel after this many seconds
};

struct CancelOrderMsg {
    MsgType  type = MsgType::CancelOrder;
    uint64_t order_id;  // exchange-assigned order ID from the ack
};

struct QueryDepthMsg {
    MsgType type = MsgType::QueryDepth;
    char    symbol[8];
};

enum class RspType : uint8_t {
    Ack           = 0x01,  // order accepted, here is your exchange order ID
    Fill          = 0x02,  // your order got matched
    CancelAck     = 0x03,  // cancellation confirmed
    DepthRsp      = 0x04,  // response to QueryDepth
    Error         = 0x05,  // rejected, reason code included
    MarketExpired = 0x06
};

struct AckMsg {
    RspType  type = RspType::Ack;
    uint64_t client_order_id;
    uint64_t exchange_order_id;
};

struct FillMsg {
    RspType  type = RspType::Fill;
    uint64_t exchange_order_id;
    double   fill_price;
    uint32_t fill_qty;
    uint32_t remaining_qty;
};

struct CancelAckMsg {
    RspType  type = RspType::CancelAck;
    uint64_t order_id;
};

struct DepthRspMsg {
    RspType  type = RspType::DepthRsp;
    char     symbol[8];
    uint32_t bid_levels;  // number of populated bid price levels
    uint32_t ask_levels;  // number of populated ask price levels
    uint32_t total_bid_qty;
    uint32_t total_ask_qty;
    double   best_bid;
    double   best_ask;
};

struct ErrorMsg {
    RspType  type = RspType::Error;
    uint64_t client_order_id;
    uint8_t  reason; // 0=unknown symbol, 1=invalid qty, 2=invalid price, 3=qty too large, 4=value too large, 5=too many open orders
};

struct MarketOrderExpiredMsg {
    RspType  type = RspType::MarketExpired;
    uint64_t exchange_order_id;
    uint32_t unfilled_qty; // qty that could not be matched
};

#pragma pack(pop)

inline std::string get_symbol_string(const char* sym) {
    size_t len = 0;
    while (len < 8 && sym[len] != '\0') {
        len++;
    }
    return std::string(sym, len);
}
