# System Architecture and Design (DESIGN.md)

This document outlines the high-performance architecture of the Market Data Feed Handler.

## 1. System Architecture
### a. Client-Server Diagram
[Server (Simulator)] <--- TCP (Binary Protocol) --- [Client (Feed Handler)]
       |                                              |
       |-- Tick Generation (GBM)                      |-- Packet Ingestion (epoll)
       |-- Client Management (epoll)                  |-- Binary Parsing (Zero-copy)
       |-- Data Broadcast                             |-- Symbol Cache (Lock-free)
                                                     |-- Visualization (Terminal UI)

### b. Thread Model
*   **Server**: 
    *   `main`: Handles orchestration and initialization.
    *   `ExchangeSimulator`: Single-threaded event loop using `epoll` for accepting connections and broadcasting ticks. Ticks are generated inline with the broadcast to minimize cross-thread jitter.
*   **Client**:
    *   `main`: Ingests command line arguments and initializes components.
    *   `epoll_wait` (Main Thread): Primary hot path for socket I/O and message parsing.
    *   `Visualizer` (Secondary Thread): Polling-based rendering loop to prevent TUI updates from blocking packet ingestion.

### c. Data Flow
1.  `TickGenerator` calculates new price using GBM.
2.  `ExchangeSimulator` packs price into binary `QuoteMessage` or `TradeMessage`.
3.  Message is sent via non-blocking TCP socket to all connected clients.
4.  Client `epoll` detects data; `MessageParser` extracts messages using a ring buffer.
5.  Parsed updates are applied to the `SymbolCache` (SeqLock protected).
6.  `Visualizer` thread takes a snapshot of the cache and renders it to the terminal.

## 2. Geometric Brownian Motion
### a. Mathematical Formulation
The price $S_t$ follows the SDE:
$dS_t = \mu S_t dt + \sigma S_t dW_t$
Where:
*   $\mu$ is the drift (expected return).
*   $\sigma$ is the volatility.
*   $dW_t = Z\sqrt{dt}$ is the Wiener process ($Z \sim N(0, 1)$).

### b. Implementation Approach
Used the **Box-Muller transform** to generate independent, standard normally distributed random numbers from uniformly distributed samples.

### c. Parameter Choices
*   $\mu = 0$ (Default): Assumes no long-term trend during simulation.
*   $\sigma \in [0.01, 0.05]$ (Randomized): Different volatility for different symbols.
*   $dt = 0.001$: Small time steps for smooth price action.

## 3. Network Layer Design
### a. Server: epoll-based multi-client handling
Uses `epoll` in edge-triggered mode to manage hundreds of clients without the $O(n)$ scaling overhead of `select()`.

### b. Client: epoll event loop implementation
Edge-triggered `epoll` for the TCP socket and `STDIN_FILENO` (to handle user exits gracefully).

### c. Buffer management
Uses pre-allocated ring buffers to handle partial TCP reads and fragmented messages.

### d. Reconnection logic
Implements exponential backoff when the server connection is lost, preventing a "thundering herd" or CPU spin effect.

## 4. Memory Management Strategy
### a. Buffer lifecycle
Zero-allocation at runtime. Messages are parsed directly from the network buffer into the cache.

### b. Allocation patterns
Static allocation of the `MemoryPool` and `SymbolCache` ensures that all memory is acquired during the binary initialization phase.

## 5. Concurrency Model
### a. Lock-free techniques
*   **SeqLock**: In `SymbolCache`, we use a sequence counter. Writers increment it (making it odd), writers increment again when done (making it even). Readers retry if the counter changes or is odd.
*   **Atomics**: Used for sequence numbers and latency tracking.

## 6. Visualization Design
### a. Update strategy
Polling at 500ms intervals ensures the terminal is updated with the latest snapshots without interfering with the nanosecond-level parser performance.

### b. ANSI escape code usage
Direct manipulation of terminal cursor (`\033[H`) and colors via ANSI codes to avoid the overhead of heavy TUI libraries like `ncurses`.

## 7. Performance Optimization
*   **CPU Affinity**: Designed for `taskset` binding.
*   **Memory Alignment**: All critical structures are aligned to 64-byte cache lines.
*   **Non-blocking IO**: No part of the ingestion path waits for the kernel.
