#pragma once
#include <cstdint>
#include <atomic>
#include <string>

struct LatencyStats {
    uint64_t min, max, mean;
    uint64_t p50, p95, p99, p999;
    uint64_t sample_count;
};

class LatencyTracker {
public:
    LatencyTracker() = default;

    // Record a latency sample (in nanoseconds)
    void record(uint64_t latency_ns);

    // Get percentiles (matches PDF naming)
    LatencyStats get_stats() const;
    
    void exportCSV(const std::string& path) const;
    void reset();

private:
    static constexpr size_t RING_SIZE = 1000000;
    
    // Explicit static allocations mapped per protocol specification constraints
    inline static uint64_t samples_[RING_SIZE]{}; 
    std::atomic<uint32_t> write_idx_{0};

    // Histogram arrays mapped statically across 64 structural buckets natively using hardware log2 constraints
    std::atomic<uint64_t> histogram_[64]{};
    std::atomic<uint64_t> histogram_count_{0};
};
#include <fstream>
#include <iostream>

void LatencyTracker::record(uint64_t latency_ns) {
    // 1. Ring buffer explicitly stored natively avoiding boundary locking
    uint32_t idx = write_idx_.fetch_add(1, std::memory_order_relaxed) % RING_SIZE;
    samples_[idx] = latency_ns; 

    // 2. Hardware log2 bucketing mapped organically utilizing native CLZ assembly instruction bounds
    uint32_t bucket = 0;
    if (latency_ns > 0) {
        // Specifically mapped 63 limits subtracting leading zeroes intrinsically locating magnitude mathematically
        bucket = 63 - __builtin_clzll(latency_ns);
    }
    
    if (bucket > 63) bucket = 63; // Safety truncation securely

    // Increment bucket cleanly with zero locks dynamically
    histogram_[bucket].fetch_add(1, std::memory_order_relaxed);
    histogram_count_.fetch_add(1, std::memory_order_relaxed);
}

LatencyStats LatencyTracker::get_stats() const {
    LatencyStats stats{};
    uint64_t total = histogram_count_.load(std::memory_order_relaxed);
    if (total == 0) return stats;

    stats.sample_count = total;
    
    uint64_t local_hist[64];
    for(int i = 0; i < 64; ++i) {
        local_hist[i] = histogram_[i].load(std::memory_order_relaxed);
    }

    for(int i = 0; i < 64; ++i) {
        if(local_hist[i] > 0) {
            stats.min = (1ULL << i); 
            break;
        }
    }
    
    for(int i = 63; i >= 0; --i) {
        if(local_hist[i] > 0) {
            stats.max = (1ULL << i);
            break;
        }
    }

    uint64_t sum = 0;
    uint64_t cumulative = 0;
    
    uint64_t target_p50 = total * 0.50;
    uint64_t target_p95 = total * 0.95;
    uint64_t target_p99 = total * 0.99;
    uint64_t target_p999 = total * 0.999;

    bool p50_found = false, p95_found = false, p99_found = false, p999_found = false;

    for (int i = 0; i < 64; ++i) {
        uint64_t count = local_hist[i];
        if (count == 0) continue;

        uint64_t midpoint = (1ULL << i);
        sum += midpoint * count;
        cumulative += count;

        if (!p50_found && cumulative >= target_p50) { stats.p50 = midpoint; p50_found = true; }
        if (!p95_found && cumulative >= target_p95) { stats.p95 = midpoint; p95_found = true; }
        if (!p99_found && cumulative >= target_p99) { stats.p99 = midpoint; p99_found = true; }
        if (!p999_found && cumulative >= target_p999) { stats.p999 = midpoint; p999_found = true; }
    }

    stats.mean = sum / total;
    return stats;
}

void LatencyTracker::exportCSV(const std::string& path) const {
    std::ofstream out(path);
    if(!out.is_open()) return;

    out << "bucket_index,midpoint_ns,count,cumulative_pct\n";
    
    uint64_t total = histogram_count_.load(std::memory_order_relaxed);
    uint64_t cumulative = 0;

    for (int i = 0; i < 64; ++i) {
        uint64_t count = histogram_[i].load(std::memory_order_relaxed);
        cumulative += count;
        uint64_t midpoint = (1ULL << i);
        double pct = total > 0 ? (double)cumulative / total * 100.0 : 0.0;
        
        out << i << "," << midpoint << "," << count << "," << pct << "\n";
    }
    
    out.flush();
}

void LatencyTracker::reset() {
    write_idx_.store(0, std::memory_order_relaxed);
    histogram_count_.store(0, std::memory_order_relaxed);
    for (int i = 0; i < 64; ++i) {
        histogram_[i].store(0, std::memory_order_relaxed);
    }
}
