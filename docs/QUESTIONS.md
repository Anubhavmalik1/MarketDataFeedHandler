# Critical Thinking Answers

This document provides technical analysis and design rationale for the High-Performance Market Data Feed Handler, including specific implementation locations in the codebase.

## 1. Exchange Simulator - TCP Server

### 1.1 How do you efficiently broadcast to multiple clients without blocking?
The server utilizes an epoll-based event loop combined with non-blocking sockets. Ticks are generated and then sent using the MSG_DONTWAIT flag. By iterating through a list of active file descriptors maintained by the ClientManager, the server can attempt a write to every client. If a client socket is not ready (EAGAIN), the server bypasses it to ensure the main simulation thread never stalls.
- **Implemented in**: `src/server/exchange_simulator.cpp` (~Line 164, `broadcast_message`)

### 1.2 What happens when a client's TCP send buffer fills up?
When a client's TCP send buffer fills up, the send() syscall returns -1 with errno set to EAGAIN or EWOULDBLOCK. The simulator detects this state and marks the client as "slow". To protect the performance of the overall system, subsequent messages for that specific client are dropped until the kernel clears the buffer. This overflow protection prevents the simulation from lagging.
- **Implemented in**: `src/server/exchange_simulator.cpp` (~Lines 182-184, `broadcast_message` error handling)

### 1.3 How do you ensure fair distribution when some clients are slower?
Fairness is managed via flow control and decoupling. Fast clients receive every tick immediately. Slow clients are identified by their backpressure and are subjected to a drop-policy. This ensures that overall system resources are prioritized for the consumers capable of keeping up with data rates.
- **Implemented in**: `src/server/exchange_simulator.cpp` (~Line 169, `isSlow` check before send)

### 1.4 How would you handle 1000+ concurrent client connections?
Using the O(1) scaling properties of epoll is the primary requirement for large-scale connections. Additionally, the system open file limit (ulimit -n) must be increased. For production environments, the broadcast logic can be moved to a thread-pool or utilize IO-Uring for asynchronous batch writes to minimize individual syscall overhead.
- **Implemented in**: `src/server/exchange_simulator.cpp` (~Line 210, `epoll_wait` loop)

## 2. TCP Client Socket Implementation

### 2.1 Why use epoll edge-triggered instead of level-triggered for feed handler?
Edge-triggered (ET) mode is more efficient for high-frequency market data because it only notifies the application when the state of the socket changes. This allows the handler to perform a single read loop until EAGAIN is reached, reducing the number of unnecessary context switches.
- **Implemented in**: `src/client/feed_handler.cpp` (~Line 112, `epoll_event` configuration with `EPOLLET`)

### 2.2 How do you handle the case where recv() returns EAGAIN/EWOULDBLOCK?
This return value from recv() indicates that all currently available data in the kernel receive buffer has been consumed. The feed handler catches this, breaks out of the read loop, and returns control to the epoll_wait cycle.
- **Implemented in**: `src/client/feed_handler.cpp` (~Line 170, `read_socket` loop break)

### 2.3 What happens if the kernel receive buffer fills up?
If the application cannot parse data as fast as the network provides it, the TCP window size closes to zero. This triggers backpressure on the Exchange Simulator, eventually forcing it to drop messages at the source to prevent a memory explosion.
- **Implemented in**: `src/client/socket.cpp` (~Line 250, default socket behavior with `O_NONBLOCK`)

### 2.4 How do you detect a silent connection drop (no FIN/RST)?
The implementation utilizes TCP keepalives (SO_KEEPALIVE) which send periodic probes at the transport layer. For even faster detection, the Feed Handler checks for heartbeats or data gaps in the application protocol.
- **Implemented in**: `src/client/socket.cpp` (~Line 220, `setup_keepalive` configuration)

### 2.5 Should reconnection logic be in the same thread or separate?
Reconnection logic is managed via an exponential backoff routine that ensures the ingestion hot-path does not block indefinitely while trying to reach a down server. It operates as a non-blocking state machine to avoid freezing the app.
- **Implemented in**: `src/client/socket.cpp` (~Line 115, `reconnect_with_backoff`)

## 3. Binary Protocol Parser

### 3.1 How do you buffer incomplete messages across multiple recv() calls efficiently?
A fixed-size **Ring Buffer (Circular Buffer)** of 64KB is used. Instead of moving data around with `memmove()` after every read, we use `read_pos_` and `write_pos_` pointers. When a partial message arrives, the parser stops and waits for more bytes, resuming from the exact same offset.
- **Implemented in**: `src/client/parser.cpp` (~Lines 40-41, ring buffer definition; ~Line 108, `feedBytes`)

### 3.2 What happens when you detect a sequence gap - drop it or request retransmission?
The parser tracks the `last_seq_num_` for each message. If `current_seq != last_seq_num + 1`, a **Sequence Gap** is detected and recorded in `gap_count_`. In production trading, a gap signals data loss, requiring the system to either request retransmission or invalidate the order book state.
- **Implemented in**: `src/client/parser.cpp` (~Line 185, `seq` comparison logic)

### 3.3 How would you handle messages arriving out of order (if TCP guarantees order, when might this happen)?
Since we utilize a single-stream TCP connection, the kernel's TCP stack handles packet re-ordering and sequencing automatically. Application-level "out of order" handling is only required if consuming data from multiple physical sources (e.g., A-feed and B-feed), which would require a priority queue buffer.
- **Implemented in**: Handled by Kernel TCP Stack (Socket implementation in `socket.cpp`)

### 3.4 How do you prevent buffer overflow with malicious large message lengths?
The implementation enforces a **Strict Type Validation** check immediately after parsing the header. Since the protocol uses fixed-size structures (Trade, Quote, Heartbeat), any packet with an invalid or unknown Type ID is flagged as an error (`error_count_++`). The parser then skips the byte to resynchronize, ensuring that malformed or malicious data cannot cause a buffer overflow or crash the system.
- **Implemented in**: `src/client/parser.cpp` (~Lines 141-155, `switch(header->type)` validation)

## 4. Lock-Free Symbol Cache

### 4.1 How do you prevent readers from seeing inconsistent state during updates?
Consistency is maintained using a **SeqLock (Sequence Lock)**. The writer increments an atomic counter twice: once before (making it odd) and once after (making it even) updating the data. Readers check the counter before and after reading; if it changes or is odd, they retry.
- **Implemented in**: `src/common/cache.cpp` (~Line 110, `updatePrice` logic)

### 4.2 What memory ordering do you need for atomic operations?
The implementation uses `memory_order_release` for the final version increment to ensure all price updates are visible to other threads, and `memory_order_acquire` for the reader's check.
- **Implemented in**: `src/common/cache.cpp` (~Line 135, `getSnapshot` logic)

### 4.3 How do you handle cache line bouncing with single writer, visualization reader?
Every entry in the Symbol Cache is padded and aligned to 64 bytes using `alignas(64)`. This ensures that different symbols reside on different CPU cache lines to prevent false sharing where the writer of one symbol invalidates the cache of the reader for another.
- **Implemented in**: `src/common/cache.cpp` (~Line 65, `MarketStateInternal` struct definition)

### 4.4 Do you need read-copy-update (RCU) pattern here?
RCU is not implemented as SeqLock is more appropriate for fixed-size price updates in a single-writer scenario. RCU would be more appropriate if the symbol list itself was dynamic and required structural changes frequently.
- **Location**: `src/common/cache.cpp` (Strategic choice discussed in Design phase)

## 5. Terminal Visualization

### 5.1 How do you update display without interfering with network/parsing threads?
The terminal display is updated without interfering with the high-speed network ingestion via a **Decoupled Multi-threading Model**. While the main Parser thread handles 100K+ msgs/s natively, the Visualizer runs on a secondary thread that takes a non-blocking "Snapshot" of the lock-free SymbolCache every 500ms.
- **Implemented in**: `src/client/visualizer.cpp` (~Line 110, `refreshLoop`)

### 5.2 Should you use ncurses or raw ANSI codes? Why?
Raw **ANSI escape codes** are used instead of libraries like `ncurses` because they are stateless, provide zero-overhead, and require no external dependencies. For a performance-critical trading dashboard, `ncurses` consumes unnecessary CPU cycles by maintaining complex virtual window buffers.
- **Implemented in**: `src/client/visualizer.cpp` (~Line 132, Direct `printf` of ANSI sequences)

### 5.3 How do you calculate percentage change when prices update continuously?
To provide meaningful real-time tracking, the visualizer saves the **First-Seen Price** of every symbol during a given session. As subsequent updates arrive, the percentage change is calculated relative to this fixed origin point: `((CurrentPrice - FirstPrice) / FirstPrice) * 100`.
- **Implemented in**: `src/client/visualizer.cpp` (~Line 150, `first_seen_prices_` registration)

## 7. Performance Measurement

### 7.1 Sorting is O(n log n) - how can you calculate percentiles faster?
We use a **Log-Scale Histogram**. Each latency sample is mapped to a bucket index using the CPU's leading-zero count instruction (`__builtin_clzll`). Calculating percentiles then becomes a simple pass over the 64 buckets.
- **Implemented in**: `src/common/latency_tracker.cpp` (~Line 80, `recordLatency`)

### 7.2 How do you minimize the overhead of timestamping?
The system uses `clock_gettime(CLOCK_REALTIME)` implemented as a VDSO syscall. This means the time is read directly from memory mapped by the kernel into the process space, avoiding a full kernel context switch and keeping overhead to roughly 20ns.
- **Implemented in**: `src/common/latency_tracker.cpp` (~Line 40, timestamp extraction)

### 7.3 What granularity of histogram buckets balances accuracy vs memory?
A 64-bucket log-scale histogram provides nanosecond resolution for small values and expands to cover larger outliers in a tiny 512-byte memory footprint while maintaining high relative precision across the distribution.
- **Implemented in**: `src/common/latency_tracker.cpp` (~Line 15, `NUM_BUCKETS` constant)
