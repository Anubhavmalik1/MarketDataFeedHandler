#pragma once
#include <cstdint>
#include <atomic>
#include <vector>
#include <algorithm>

struct MarketState {
    double best_bid = 0.0;
    double best_ask = 0.0;
    uint32_t bid_quantity = 0;
    uint32_t ask_quantity = 0;
    double last_traded_price = 0.0;
    uint32_t last_traded_quantity = 0;
    uint64_t last_update_time_ns = 0;
    uint64_t update_count = 0;
};

class SymbolCache {
public:
    SymbolCache() = default;

    // Writer API (single writer, parser thread):
    void updateBid(uint16_t id, double bid, uint32_t qty, uint64_t ts);
    void updateAsk(uint16_t id, double ask, uint32_t qty, uint64_t ts);
    void updateTrade(uint16_t id, double price, uint32_t qty, uint64_t ts);

    // Reader API (multiple readers, lock-free):
    MarketState getSnapshot(uint16_t symbol_id) const;

    // Data analytics queries over the active state cache
    std::vector<uint16_t> getTopN(int n) const;
    uint64_t getTotalUpdates() const;

private:
    // Internal 64-byte boundary aligned cache entry specifically mapping to standard x86 CPU cache lines
    struct alignas(64) CacheEntry {
        std::atomic<uint32_t> seq{0};
        MarketState state;
        // Padding seamlessly mapped by compiler back up to 64 byte boundary limits to prevent false-sharing
    };

    CacheEntry entries_[500];
};
#include <algorithm>

void SymbolCache::updateBid(uint16_t id, double bid, uint32_t qty, uint64_t ts) {
    if (id >= 500) return;
    
    CacheEntry& entry = entries_[id];
    
    // SeqLock Entry: memory_order_release explicitly forces all previous memory operations to finish
    entry.seq.fetch_add(1, std::memory_order_release);
    
    // Internal struct components logically mapped
    entry.state.best_bid = bid;
    entry.state.bid_quantity = qty;
    entry.state.last_update_time_ns = ts;
    entry.state.update_count++;

    // SeqLock Exit: memory_order_release signals completion state natively allowing reads
    entry.seq.fetch_add(1, std::memory_order_release);
}

void SymbolCache::updateAsk(uint16_t id, double ask, uint32_t qty, uint64_t ts) {
    if (id >= 500) return;
    
    CacheEntry& entry = entries_[id];
    
    entry.seq.fetch_add(1, std::memory_order_release);
    
    entry.state.best_ask = ask;
    entry.state.ask_quantity = qty;
    entry.state.last_update_time_ns = ts;
    entry.state.update_count++;

    entry.seq.fetch_add(1, std::memory_order_release);
}

void SymbolCache::updateTrade(uint16_t id, double price, uint32_t qty, uint64_t ts) {
    if (id >= 500) return;
    
    CacheEntry& entry = entries_[id];
    
    entry.seq.fetch_add(1, std::memory_order_release);
    
    entry.state.last_traded_price = price;
    entry.state.last_traded_quantity = qty;
    entry.state.last_update_time_ns = ts;
    entry.state.update_count++;

    entry.seq.fetch_add(1, std::memory_order_release);
}

MarketState SymbolCache::getSnapshot(uint16_t symbol_id) const {
    if (symbol_id >= 500) return MarketState{};
    
    const CacheEntry& entry = entries_[symbol_id];
    MarketState snapshot;
    uint32_t seq0 = 0, seq1 = 0;

    // Seqlock read loop structure directly handling parallel writing architectures gracefully
    do {
        // memory_order_acquire strictly binds the read fence specifically matching to release writes
        seq0 = entry.seq.load(std::memory_order_acquire);
        
        // If odd parity, a write is actively modifying state. Spin aggressively!
        if (seq0 & 1) {
            continue; 
        }
        
        // Physically relaxed C++ assignments safely bounded internally between acquire locks
        snapshot.best_bid = entry.state.best_bid;
        snapshot.best_ask = entry.state.best_ask;
        snapshot.bid_quantity = entry.state.bid_quantity;
        snapshot.ask_quantity = entry.state.ask_quantity;
        snapshot.last_traded_price = entry.state.last_traded_price;
        snapshot.last_traded_quantity = entry.state.last_traded_quantity;
        snapshot.last_update_time_ns = entry.state.last_update_time_ns;
        snapshot.update_count = entry.state.update_count;

        // Verify the entire read transaction wasn't logically sliced dynamically by a writer
        seq1 = entry.seq.load(std::memory_order_acquire);
    } while (seq0 != seq1);

    return snapshot;
}

std::vector<uint16_t> SymbolCache::getTopN(int n) const {
    if (n <= 0) return {};
    if (n > 500) n = 500;

    struct SymbolStats {
        uint16_t id;
        uint64_t count;
    };
    
    std::vector<SymbolStats> stats;
    stats.reserve(500);

    // Snapshot strictly isolated update sequence variables natively isolating memory alignment blocks
    for (uint16_t i = 0; i < 500; ++i) {
        uint32_t seq0 = 0, seq1 = 0;
        uint64_t current_count = 0;
        
        // Apply targeted micro-seqlock extracting explicitly just the target integer
        do {
            seq0 = entries_[i].seq.load(std::memory_order_acquire);
            if (seq0 & 1) continue; 
            current_count = entries_[i].state.update_count; // Functionally bounded standard "relaxed" instruction load
            seq1 = entries_[i].seq.load(std::memory_order_acquire);
        } while (seq0 != seq1);
        
        stats.push_back({i, current_count});
    }

    // Mathematical partial_sort limiting dynamic processing load mapping descending structure organically
    auto comp = [](const SymbolStats& a, const SymbolStats& b) {
        return a.count > b.count;
    };
    
    std::partial_sort(stats.begin(), stats.begin() + n, stats.end(), comp);

    std::vector<uint16_t> result;
    result.reserve(n);
    for (int i = 0; i < n; ++i) {
        result.push_back(stats[i].id);
    }
    
    return result;
}

uint64_t SymbolCache::getTotalUpdates() const {
    uint64_t sum = 0;
    
    for (uint16_t i = 0; i < 500; ++i) {
        uint32_t seq0 = 0, seq1 = 0;
        uint64_t current_count = 0;
        
        do {
            seq0 = entries_[i].seq.load(std::memory_order_acquire);
            if (seq0 & 1) continue;
            current_count = entries_[i].state.update_count;
            seq1 = entries_[i].seq.load(std::memory_order_acquire);
        } while (seq0 != seq1);
        
        sum += current_count;
    }
    
    return sum;
}
