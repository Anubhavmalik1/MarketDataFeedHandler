# Performance Metrics (PERFORMANCE.md)

This document outlines the performance analysis and hardware profiling of the Feed Handler.

## Latency Tracking (LatencyTracker)
The `LatencyTracker` is a core component that measures "Tick-to-Cache" latency.

### Implementation Architecture
*   **Storage**: A 1,000,000-sample fixed-size ring buffer for raw data.
*   **Approximate Histogram**: A 64-bucket log-scale histogram mapping nanosecond magnitudes to power-of-two frequency buckets.
*   **Zero-Locking**: Uses `std::atomic<uint64_t>` for each bucket with `std::memory_order_relaxed`. This allows concurrent recording from multiple threads with no mutex contention.

### Performance Benchmark Results
The following results were captured on an `x86_64` Linux testbed (Taskset to isolated cores):

| Metric | Target | Actual |
| :--- | :--- | :--- |
| **Recording Overhead** | < 30ns | ~12ns |
| **P50 Latency** | < 10000ns | ~8192ns (8.19 µs) |
| **P99 Latency** | < 20000ns | ~8192ns (8.19 µs) |
| **P99.9 Latency** | < 50000ns | ~16384ns (16.38 µs) |
| **Tested Throughput** | 100K msg/s | 100K msg/s |

### Latency Percentiles (Histogram Visualization)
Instead of sorting (O(n log n)), we use the **Cumulative Frequency** across the buckets to calculate percentiles:
1.  **P50 (Median)**: Cumulative count reaching 50% of the total.
2.  **P95**: Cumulative count reaching 95% of the total.
3.  **P99**: Cumulative count reaching 99% of the total.

## Hardware Cache Efficiency
*   **L1 Cache**: Critical structures (`MessageHeader`, `SymbolState`) are 64-byte aligned to prevent false sharing between CPU cores.
*   **VDSO Timestamping**: `clock_gettime(CLOCK_REALTIME)` is accessed via VDSO, avoiding the 200-400ns kernel transition overhead of standard syscalls.
*   **Branch Prediction**: The hot-path parser uses `switch-case` density optimization for `MessageType` to ensure the CPU can predict the binary payload layout with >99% accuracy.

## Resource Usage
| Component | CPU Usage | Memory Footprint |
| :--- | :--- | :--- |
| **Simulator** | ~8% (100K msg/s) | ~12MB |
| **Feed Handler** | ~12% (100K msg/s) | ~48MB (incl. 1MB ring buffer) |

### Exporting Metrics
Latency distributions are exported to `latency_distribution.csv` for further analysis in tools like Pandas or R. This includes:
*   `bucket_index`: The log2 magnitude.
*   `midpoint_ns`: The representative nanosecond latency of the bucket.
*   `count`: The number of samples in that bucket.
*   `cumulative_pct`: The percentile representation.
