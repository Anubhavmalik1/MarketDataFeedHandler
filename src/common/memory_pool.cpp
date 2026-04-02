#pragma once
#include <cstdint>
#include <atomic>
#include <cstddef>
#include <new>

template <typename T, size_t PoolSize>
class alignas(64) MemoryPool {
private:
    struct alignas(64) Node {
        alignas(alignof(T)) uint8_t data[sizeof(T)];
        std::atomic<size_t> next;
    };

    Node pool_[PoolSize];
    std::atomic<size_t> head_{0};

public:
    MemoryPool() {
        // Pre-allocates PoolSize objects in contiguous aligned memory
        for (size_t i = 0; i < PoolSize - 1; ++i) {
            pool_[i].next.store(i + 1, std::memory_order_relaxed);
        }
        pool_[PoolSize - 1].next.store(static_cast<size_t>(-1), std::memory_order_relaxed);
    }

    ~MemoryPool() = default;

    // acquire() returns T* (lock-free, atomic index)
    T* acquire() {
        size_t h = head_.load(std::memory_order_acquire);
        while (h != static_cast<size_t>(-1)) {
            size_t next_free = pool_[h].next.load(std::memory_order_relaxed);
            if (head_.compare_exchange_weak(h, next_free, std::memory_order_acquire, std::memory_order_relaxed)) {
                return reinterpret_cast<T*>(&pool_[h].data);
            }
        }
        return nullptr; // Pool is exhausted
    }

    // release(T*) returns void
    void release(T* ptr) {
        if (!ptr) return;
        
        // Find index of the element being released
        Node* node = reinterpret_cast<Node*>(reinterpret_cast<uint8_t*>(ptr) - offsetof(Node, data));
        size_t index = static_cast<size_t>(node - pool_);
        
        size_t h = head_.load(std::memory_order_acquire);
        do {
            pool_[index].next.store(h, std::memory_order_relaxed);
        } while (!head_.compare_exchange_weak(h, index, std::memory_order_release, std::memory_order_acquire));
    }
};
#include "protocol.h"

// Define basic explicit template instantiations to ensure the template code
// is correctly parsed and compiled when the common library builds.

template class MemoryPool<TradeMessage, 1024>;
template class MemoryPool<QuoteMessage, 1024>;
template class MemoryPool<HeartbeatMessage, 100>;
