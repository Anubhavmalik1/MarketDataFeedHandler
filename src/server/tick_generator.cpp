#pragma once
#include <vector>
#include <random>
#include <atomic>
#include <cstdint>
#include <cstddef>
#include "common/protocol.h" 

struct SymbolState {
    double price;
    double drift;       // mu
    double volatility;  // sigma
    double dt;
    double spread_pct;
    uint64_t tick_count;
};

class TickGenerator {
public:
    explicit TickGenerator(uint16_t num_symbols = 10);
    void initialize();
    size_t generateTick(uint16_t symbol_id, void* out_buf);
private:
    double get_standard_normal();
    uint64_t get_current_timestamp_ns();
    uint32_t calculate_checksum(const void* data, size_t length);

    uint16_t num_symbols_;
    std::vector<SymbolState> symbols_;
    std::atomic<uint32_t> seq_num_;

    std::mt19937_64 rng_;
    std::uniform_real_distribution<double> uniform_dist_{0.0, 1.0};
    std::uniform_int_distribution<uint32_t> qty_dist_{1, 1000};
    
    bool has_cached_normal_{false};
    double cached_normal_{0.0};
};

#define _USE_MATH_DEFINES
#include <cmath>
#include <time.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

TickGenerator::TickGenerator(uint16_t num_symbols)
    : num_symbols_(num_symbols),
      symbols_(num_symbols),
      seq_num_(1),
      rng_(std::random_device{}()) {
}

void TickGenerator::initialize() {
    std::uniform_real_distribution<double> price_dist(100.0, 5000.0);
    std::uniform_real_distribution<double> sigma_dist(0.01, 0.06);
    std::uniform_real_distribution<double> spread_dist(0.0005, 0.002);

    for (uint16_t i = 0; i < num_symbols_; ++i) {
        symbols_[i].price = price_dist(rng_);
        symbols_[i].drift = 0.0;
        symbols_[i].volatility = sigma_dist(rng_);
        symbols_[i].dt = 0.001;
        symbols_[i].spread_pct = spread_dist(rng_);
        symbols_[i].tick_count = 0;
    }
}

double TickGenerator::get_standard_normal() {
    if (has_cached_normal_) {
        has_cached_normal_ = false;
        return cached_normal_;
    }

    double u1, u2;
    do {
        u1 = uniform_dist_(rng_);
    } while (u1 <= 0.0); // u1 must be in (0, 1] to prevent log(0)
    u2 = uniform_dist_(rng_);

    double mag = std::sqrt(-2.0 * std::log(u1));
    double z0 = mag * std::cos(2.0 * M_PI * u2);
    double z1 = mag * std::sin(2.0 * M_PI * u2);

    cached_normal_ = z1;
    has_cached_normal_ = true;

    return z0;
}

uint64_t TickGenerator::get_current_timestamp_ns() {
    struct timespec ts;
    // Uses CLOCK_REALTIME as per requirements
    clock_gettime(CLOCK_REALTIME, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * 1000000000ULL + ts.tv_nsec;
}

uint32_t TickGenerator::calculate_checksum(const void* data, size_t length) {
    const uint8_t* p = static_cast<const uint8_t*>(data);
    uint32_t checksum = 0;
    for (size_t i = 0; i < length; ++i) {
        checksum ^= p[i];
    }
    return checksum;
}

size_t TickGenerator::generateTick(uint16_t symbol_id, void* out_buf) {
    if (symbol_id >= num_symbols_ || !out_buf) {
        return 0; // Handle invalid request gracefully
    }

    SymbolState& sym = symbols_[symbol_id];

    // GBM formula: dS = mu * S * dt + sigma * S * dW
    // Using dW = Z * sqrt(dt)
    double Z = get_standard_normal();
    double dW = Z * std::sqrt(sym.dt);
    double dS = sym.drift * sym.price * sym.dt + sym.volatility * sym.price * dW;
    
    sym.price += dS;
    if (sym.price < 0.01) {
        sym.price = 0.01; // Prevent negative and zero prices
    }
    sym.tick_count++;

    // Determine message type (70% quote, 30% trade)
    double r = uniform_dist_(rng_);
    bool is_quote = (r <= 0.70);

    // Global monotonic sequence number
    uint32_t current_seq = seq_num_.fetch_add(1, std::memory_order_relaxed);
    uint64_t current_ts = get_current_timestamp_ns();

    size_t message_size = 0;

    if (is_quote) {
        QuoteMessage* msg = static_cast<QuoteMessage*>(out_buf);
        
        msg->header.type = MessageType::QUOTE;
        msg->header.seq_num = current_seq;
        msg->header.timestamp_ns = current_ts;
        msg->header.symbol_id = symbol_id;

        double spread = sym.price * sym.spread_pct;
        
        msg->payload.bid_price = sym.price - (spread / 2.0);
        msg->payload.ask_price = sym.price + (spread / 2.0);
        
        msg->payload.bid_qty = qty_dist_(rng_);
        msg->payload.ask_qty = qty_dist_(rng_);
        
        // Final checksum calculation
        msg->payload.checksum = 0; 
        size_t checksum_length = sizeof(MessageHeader) + sizeof(QuotePayload) - sizeof(uint32_t);
        msg->payload.checksum = calculate_checksum(msg, checksum_length);

        message_size = sizeof(QuoteMessage);
    } else {
        TradeMessage* msg = static_cast<TradeMessage*>(out_buf);
        
        msg->header.type = MessageType::TRADE;
        msg->header.seq_num = current_seq;
        msg->header.timestamp_ns = current_ts;
        msg->header.symbol_id = symbol_id;

        msg->payload.price = sym.price;

        msg->payload.quantity = qty_dist_(rng_);
        
        // Final checksum calculation
        msg->payload.checksum = 0;
        size_t checksum_length = sizeof(MessageHeader) + sizeof(TradePayload) - sizeof(uint32_t);
        msg->payload.checksum = calculate_checksum(msg, checksum_length);

        message_size = sizeof(TradeMessage);
    }

    return message_size;
}
