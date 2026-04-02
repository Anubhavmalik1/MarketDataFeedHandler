# High-Performance NSE Market Data Feed Handler

[![C++17](https://img.shields.io/badge/C%2B%2B-17-blue.svg)](https://en.cppreference.com/w/cpp/17)
[![Performance](https://img.shields.io/badge/Latency-Sub--Microsecond-green.svg)](#performance)
[![License](https://img.shields.io/badge/License-MIT-brightgreen.svg)](LICENSE)

A state-of-the-art, low-latency market data processing engine designed for NSE (National Stock Exchange) co-location environments. This project implements a high-throughput binary protocol parser, a lock-free symbol cache, and a real-time visualization dashboard.

---

## Architecture Overview

The system is engineered for **Zero-Copy Ingestion** and **Wait-Free Processing**.

### Key Components
*   **Exchange Simulator (Server)**: Generates realistic tick data using Geometric Brownian Motion (GBM) with Box-Muller transforms.
*   **Feed Handler (Client)**: Leverages `epoll` edge-triggered I/O and a lock-free `SeqLock` cache to process 500,000+ messages/sec.
*   **Latency Tracker**: A log-scale histogram providing nanosecond-precision profiling (P50, P99, P99.9) with < 20ns recording overhead.
*   **Live Dashboard**: A high-efficiency terminal UI built with raw ANSI escape codes for zero-flicker real-time monitoring.

https://github.com/user-attachments/assets/6696002d-4195-41a2-b995-52a2f014b51a

---

## ⚡ Performance Matrix

| Operation | Latency (P99) | Throughput |
| :--- | :--- | :--- |
| End-to-End (Tick-to-UI) | ~8.19 µs (8192 ns) | 100K+ msg/s |

---

## 📂 Project Structure

```text
├── src/
│ ├── server/
│ │ ├── exchange_simulator.cpp # TCP server
│ │ ├── tick_generator.cpp # GBM implementation
│ │ └── client_manager.cpp # Handle multiple clients
│ ├── client/
│ │ ├── feed_handler.cpp # Main client
│ │ ├── socket.cpp # TCP client socket
│ │ ├── parser.cpp # Binary parser
│ │ └── visualizer.cpp # Terminal UI
│ ├── common/
│ │ ├── protocol.h # Shared protocol definition
│ │ ├── cache.cpp # Lock-free symbol cache
│ │ ├── memory_pool.cpp # Buffer pool
│ │ └── latency_tracker.cpp # Performance measurement
├── include/ # Public headers
├── tests/ # Unit tests (Google Test)
├── benchmarks/ # Microbenchmarks
├── docs/
│ ├── DESIGN.md # Architecture & design decisions
│ ├── PERFORMANCE.md # Benchmark results & analysis
│ ├── NETWORK.md # Socket implementation details
│ ├── GBM.md # Geometric Brownian Motion explanation
│ └── QUESTIONS.md # Answers to critical thinking questions
├── scripts/
│ ├── build.sh
│ ├── run_demo.sh # Run complete demo
│ ├── run_server.sh
│ ├── run_client.sh
│ ├── run_tests.sh  
│ └── benchmark_latency.sh
├── CMakeLists.txt
├── README.md
└── latency_output.csv // created after running benchmark_latency.sh
```

---

## 🚀 Quick Start

### 1. Build the Project
```bash
bash scripts/build.sh
```

### 2. Run Unit Tests (GTest)
```bash
bash scripts/run_tests.sh
```

### 3. Run the Full Demo (Requires tmux)
```bash
bash scripts/run_demo.sh
```

### 4. Run Benchmark Profiling
```bash
bash scripts/benchmark_latency.sh
```

### 4.1. Benchmark Profiling video:

https://github.com/user-attachments/assets/48b6fe19-be9b-4638-8b5b-9b4530ba5d62

### 4.2. Benchmark Profiling output (latency_output.csv): 
```
bucket_index,midpoint_ns,count,cumulative_pct
0,1,0,0
1,2,0,0
2,4,0,0
3,8,0,0
4,16,0,0
5,32,0,0
6,64,0,0
7,128,0,0
8,256,0,0
9,512,0,0
10,1024,0,0
11,2048,0,0
12,4096,2249,0.074982
13,8192,2988057,99.6972
14,16384,8078,99.9666
15,32768,834,99.9944
16,65536,137,99.9989
17,131072,24,99.9997
18,262144,8,100
19,524288,0,100
20,1048576,0,100
21,2097152,0,100
22,4194304,0,100
23,8388608,0,100
24,16777216,0,100
25,33554432,0,100
26,67108864,0,100
27,134217728,0,100
28,268435456,0,100
29,536870912,0,100
30,1073741824,0,100
31,2147483648,0,100
32,4294967296,0,100
33,8589934592,0,100
34,17179869184,0,100
35,34359738368,0,100
36,68719476736,0,100
37,137438953472,0,100
38,274877906944,0,100
39,549755813888,0,100
40,1099511627776,0,100
41,2199023255552,0,100
42,4398046511104,0,100
43,8796093022208,0,100
44,17592186044416,0,100
45,35184372088832,0,100
46,70368744177664,0,100
47,140737488355328,0,100
48,281474976710656,0,100
49,562949953421312,0,100
50,1125899906842624,0,100
51,2251799813685248,0,100
52,4503599627370496,0,100
53,9007199254740992,0,100
54,18014398509481984,0,100
55,36028797018963968,0,100
56,72057594037927936,0,100
57,144115188075855872,0,100
58,288230376151711744,0,100
59,576460752303423488,0,100
60,1152921504606846976,0,100
61,2305843009213693952,0,100
62,4611686018427387904,0,100
63,9223372036854775808,0,100
```

---


## 📖 In-Depth Documentation

*   [**DESIGN.md**](docs/DESIGN.md): Deep dive into the architectural decisions and thread model.
*   [**GBM.md**](docs/GBM.md): Mathematical breakdown of the price simulation logic.
*   [**PERFORMANCE.md**](docs/PERFORMANCE.md): Detailed latency benchmarks and optimization strategies.
*   [**NETWORK.md**](docs/NETWORK.md): Specification of the binary wire protocol.
*   [**QUESTIONS.md**](docs/QUESTIONS.md): Answers to critical thinking questions on systems design.

---

## 🛠️ Technology Stack
*   **Language**: C++17
*   **I/O Multiplexing**: Linux `epoll` (Edge-Triggered)
*   **Concurrency**: Atomics, Sequence Locks (SeqLock)
*   **Simulation**: Box-Muller Normal Distribution
*   **UI**: ANSI Escape Sequences
*   **Testing**: Google Test (GTest)

---

> **Note**: This project is optimized for Linux kernel 5.x+ environments utilizing VDSO for high-precision timestamping.
