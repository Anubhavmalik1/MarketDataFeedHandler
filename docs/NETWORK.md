# Network Layer (NETWORK.md)

This document describes the high-performance networking stack used for binary market data transmission.

## Binary Protocol
Messages are packed and transmitted in native binary format over TCP sockets to minimize protocol serialization overhead.

### Packed Structures
*   **MessageHeader** (16 Bytes):
    *   `MessageType` (2B): TRADE (1) or QUOTE (2)
    *   `uint32_t seq_num`: Monotonic global sequence number
    *   `uint64_t timestamp_ns`: Nanoseconds since epoch (UTC)
    *   `uint16_t symbol_id`: Unique identifier [0, 65535]
*   **TradePayload** (16 Bytes): 
    *   `double price`, `uint32_t qty`, `uint32_t checksum`
*   **QuotePayload** (28 Bytes): 
    *   `double bid`, `double ask`, `uint32_t bid_qty`, `uint32_t ask_qty`, `uint32_t checksum`

## Server: epoll-based Broadcast
The `ExchangeSimulator` uses an **epoll event loop** to handle hundreds of client connections.
1.  **Accept Loop**: New connections are set to `O_NONBLOCK` and `TCP_NODELAY` (to disable Nagle's algorithm).
2.  **Broadcast Hot-Path**:
    *   When a tick is generated, it iterates through all active client file descriptors.
    *   `send()` is called with `MSG_NOSIGNAL` to prevent the process from terminating on $EPIPE$.
    *   **Flow Control**: If a client's TCP send buffer is full ($EAGAIN$), the server increments a "Slow Client" counter and drops the subsequent message for that specific client to protect the simulator's throughput.

## Client: epoll ingestion
The `feed_handler` uses a 64KB kernel-level receive buffer. 
1.  **Edge-Triggered epoll**: Handled via `EPOLLET` to read until $EAGAIN$.
2.  **Zero-copy Ingestion**: Incoming bytes are fed into a **MessageParser Ring Buffer**. The parser uses `reinterpret_cast` across the buffer boundaries, avoiding intermediate `std::string` or `std::vector` allocations.
3.  **Checksum Validation**: Every message is validated using a bitwise XOR-based checksum before being applied to the symbol cache.

## Resiliency
*   **TCP Keepalive**: Enabled to detect silent link failures.
*   **Exponential Backoff**: If the connection drops, the client retries with a sleep period that doubles each time ($1s, 2s, 4s, \dots, 32s$), preventing CPU spikes during outages.
