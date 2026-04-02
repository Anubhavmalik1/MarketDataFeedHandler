#pragma once

#include <cstdint>

// MessageType enum
enum class MessageType : uint16_t {
    TRADE = 0x01,
    QUOTE = 0x02,
    HEARTBEAT = 0x03
};

#pragma pack(push, 1)

// MessageHeader: 16 bytes
struct MessageHeader {
    MessageType type;       // 2 bytes
    uint32_t seq_num;       // 4 bytes
    uint64_t timestamp_ns;  // 8 bytes
    uint16_t symbol_id;     // 2 bytes
} __attribute__((packed));

// TradePayload: 16 bytes
struct TradePayload {
    double price;           // 8 bytes
    uint32_t quantity;      // 4 bytes
    uint32_t checksum;      // 4 bytes
} __attribute__((packed));

// QuotePayload: 28 bytes
struct QuotePayload {
    double bid_price;       // 8 bytes
    uint32_t bid_qty;       // 4 bytes
    double ask_price;       // 8 bytes
    uint32_t ask_qty;       // 4 bytes
    uint32_t checksum;      // 4 bytes
} __attribute__((packed));

// HeartbeatPayload: 4 bytes
struct HeartbeatPayload {
    uint32_t checksum;      // 4 bytes
} __attribute__((packed));

// Full message unions
union TradeMessage {
    struct {
        MessageHeader header;
        TradePayload payload;
    } __attribute__((packed));
    uint8_t raw_bytes[sizeof(MessageHeader) + sizeof(TradePayload)];
} __attribute__((packed));

union QuoteMessage {
    struct {
        MessageHeader header;
        QuotePayload payload;
    } __attribute__((packed));
    uint8_t raw_bytes[sizeof(MessageHeader) + sizeof(QuotePayload)];
} __attribute__((packed));

union HeartbeatMessage {
    struct {
        MessageHeader header;
        HeartbeatPayload payload;
    } __attribute__((packed));
    uint8_t raw_bytes[sizeof(MessageHeader) + sizeof(HeartbeatPayload)];
} __attribute__((packed));

#pragma pack(pop)
