#pragma once

#include <cstdint>
#include <string>
#include <variant>
#include <vector>

namespace protocols {

// --- Enums ---

enum class Direction : int {
    D_Buy = 0,
    D_Sell = 1,
};

enum class OffsetFlag : int {
    OF_Open = 0,
    OF_Close = 1,
    OF_ForceClose = 2,
    OF_CloseToday = 3,
    OF_CloseYesterday = 4,
};

enum class OrderType : int {
    ODT_Limit = 0,
    ODT_FAK = 1,
    ODT_Market = 2,
    ODT_FOK = 3,
};

enum class OrderStatus : int {
    OS_Accepted = 0,
    OS_Queuing = 1,
    OS_Canceled = 2,
    OS_AllTraded = 3,
    OS_Rejected = 4,
};

struct ExchangeMessage {
    std::string exchange_id;
    int32_t exchange_ref;
};

struct ProductMessage {
    std::string product_id;
    int32_t exchange_ref;
    int32_t product_ref;
};

struct InstrumentMessage {
    int32_t instrument_id;
    std::string symbol;
    int32_t exchange_ref;
    int32_t product_ref;
    double strike_price;
    int32_t multiple;
    double tick;
    int32_t expire_date;
    int32_t product_class;
    int32_t options_type;
    double upper_limit_price;
    double lower_limit_price;
};

struct PrePositionMessage {
    int32_t account_ref;
    int32_t instrument_ref;
    int32_t position_direction;
    int32_t pre_position;
};

struct InputOrderMessage {
    int32_t instrument_ref;
    Direction direction;
    OffsetFlag offset_flag;
    double price;
    int32_t volume;
    int32_t order_ref;
    OrderType order_type;
    int32_t order_group_id;
    int32_t uid;
};

struct CancelOrderMessage {
    int32_t exchange_ref;
    int64_t order_sys_id;
    int32_t uid;
};

struct FailedCancelOrderMessage {
    int32_t exchange_ref;
    int64_t order_sys_id;
    int32_t error_no;
};

struct OrderFeedMessage {
    int32_t instrument_ref;
    int64_t order_sys_id;
    int32_t order_ref;
    double price;
    int32_t order_volume;
    int32_t trade_volume;
    Direction direction;
    OffsetFlag offset_flag;
    OrderType order_type;
    OrderStatus order_status;
    int32_t error_no;
    int32_t order_group_id;
    int64_t timestamp;
};

struct InputQuoteMessage {
    int32_t instrument_ref;
    int32_t order_ref;
    double bid_price;
    int32_t bid_volume;
    double ask_price;
    int32_t ask_volume;
    OffsetFlag bid_offset_flag;
    OffsetFlag ask_offset_flag;
    int32_t uid;
};

struct CancelQuoteMessage {
    int32_t exchange_ref;
    int64_t quote_sys_id;
    int32_t uid;
};

struct FailedCancelQuoteMessage {
    int32_t exchange_ref;
    int64_t quote_sys_id;
    int32_t error_no;
};

struct QuoteFeedMessage {
    int32_t instrument_ref;
    int64_t quote_sys_id;
    int64_t bid_order_sys_id;
    int64_t ask_order_sys_id;
    int32_t order_ref;
    double bid_price;
    int32_t bid_volume;
    double ask_price;
    int32_t ask_volume;
    OffsetFlag bid_offset_flag;
    OffsetFlag ask_offset_flag;
    int32_t error_no;  // 依赖于 CppTrader::Matching::ErrorCode, YD_ERROR
    int32_t order_group_id;
    int64_t timestamp;
};

struct TradeFeedMessage {
    int32_t instrument_ref;
    int64_t order_sys_id;
    int32_t order_ref;
    double price;
    int32_t volume;
    Direction direction;
    OffsetFlag offset_flag;
    int32_t trade_id;
    int32_t order_group_id;
    int64_t timestamp;
};

struct LoginMessage {
    std::string username;
    std::string password;
};

struct SettleMessage {
    int32_t instrument_id;
    std::string symbol;
    int32_t exchange_ref;
    int32_t product_ref;
    double settle_price;
};

struct RequestMessage {
    std::variant<
        InputOrderMessage,
        CancelOrderMessage,
        InputQuoteMessage,
        CancelQuoteMessage,
        LoginMessage,
        SettleMessage>
        message_type;
};

struct LoginResponse {
    int32_t error_code;
    std::string error_message;
    int32_t max_order_ref;
};

struct TradingStatusUpdateMessage {
    int32_t scope;  // 对应 instrument_ref, product_ref, exchange_ref
    int32_t trading_status;
    int32_t segment_time;
};

struct CaughtUpMessage {
    std::vector<TradingStatusUpdateMessage> trading_status;
};

struct ResponseMessage {
    std::variant<
        OrderFeedMessage,
        FailedCancelOrderMessage,
        QuoteFeedMessage,
        FailedCancelQuoteMessage,
        TradeFeedMessage,
        LoginResponse,
        InstrumentMessage,
        PrePositionMessage,
        ExchangeMessage,
        ProductMessage,
        CaughtUpMessage,
        TradingStatusUpdateMessage>
        message_type;
};

}  // namespace protocols
