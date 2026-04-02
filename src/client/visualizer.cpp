#pragma once
#include <atomic>
#include <thread>
#include <unordered_map>
#include <cstdint>
#include <string>
#include "../common/cache.cpp"

class Visualizer {
public:
    Visualizer(SymbolCache& cache);
    ~Visualizer();

    void start();
    void stop();
    
    void incrementMessages(uint64_t n);
    void incrementGaps();
    void resetStats();

private:
    void refreshLoop();

    SymbolCache& cache_;
    std::thread render_thread_;
    std::atomic<bool> running_{false};

    std::atomic<uint64_t> total_messages_{0};
    std::atomic<uint64_t> gap_count_{0};

    // Tracking for percentage changes natively mapped safely over iteration
    std::unordered_map<uint16_t, double> first_seen_prices_;

    uint64_t start_time_ns_ = 0;
    uint64_t last_msg_count_ = 0;
};
#include <iostream>
#include <chrono>
#include <vector>
#include <iomanip>
#include <csignal>
#include <sys/ioctl.h>
#include <unistd.h>
#include <cstdio>
#include <cmath>

volatile sig_atomic_t g_window_resized = 0;

void sigwinch_handler(int /*sig*/) {
    g_window_resized = 1;
}

Visualizer::Visualizer(SymbolCache& cache) : cache_(cache) {
    struct sigaction sa;
    sa.sa_handler = sigwinch_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    sigaction(SIGWINCH, &sa, nullptr);
}

Visualizer::~Visualizer() {
    stop();
}

void Visualizer::start() {
    if (running_.exchange(true)) return;

    // Hides cursor and completely clears screen securely
    std::printf("\033[?25l\033[2J");
    std::fflush(stdout);

    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    start_time_ns_ = ts.tv_sec * 1000000000ULL + ts.tv_nsec;
    last_msg_count_ = 0;

    render_thread_ = std::thread(&Visualizer::refreshLoop, this);
}

void Visualizer::stop() {
    if (!running_.exchange(false)) return;

    if (render_thread_.joinable()) {
        render_thread_.join();
    }

    // Restores cursor visibility gracefully
    std::printf("\033[?25h\n");
    std::fflush(stdout);
}

void Visualizer::incrementMessages(uint64_t n) {
    total_messages_.fetch_add(n, std::memory_order_relaxed);
}

void Visualizer::incrementGaps() {
    gap_count_.fetch_add(1, std::memory_order_relaxed);
}

void Visualizer::resetStats() {
    total_messages_.store(0, std::memory_order_relaxed);
    gap_count_.store(0, std::memory_order_relaxed);
    
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    start_time_ns_ = ts.tv_sec * 1000000000ULL + ts.tv_nsec;
    last_msg_count_ = 0;
}

void Visualizer::refreshLoop() {
    struct winsize ws;
    ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws);

    while (running_) {
        if (g_window_resized) {
            ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws);
            std::printf("\033[2J"); // Clear screen securely on dynamic resize boundary
            g_window_resized = 0;
        }

        struct timespec current_ts;
        clock_gettime(CLOCK_MONOTONIC, &current_ts);
        uint64_t now_ns = current_ts.tv_sec * 1000000000ULL + current_ts.tv_nsec;
        
        double uptime_sec = (now_ns - start_time_ns_) / 1e9;
        
        uint64_t current_msgs = total_messages_.load(std::memory_order_relaxed);
        uint64_t delta_msgs = current_msgs - last_msg_count_;
        last_msg_count_ = current_msgs;
        
        // Output formatting aggressively bypassing dynamic allocation (std::cout) overhead
        std::printf("\033[H");
        
        std::printf("\033[1;36m=== NSE Market Data Explorer ===\033[0m\n");
        // Rate mapped across exactly 500ms intervals natively meaning * 2 = per second
        std::printf("Uptime: %8.1fs | Total Msgs: %10lu | Rate: %8lu msg/s | Gaps: %lu\n\n",
                    uptime_sec, current_msgs, delta_msgs * 2, gap_count_.load(std::memory_order_relaxed));

        std::printf("\033[1m%-8s | %-10s | %-10s | %-10s | %-10s | %-8s | %-10s\033[0m\n",
                    "Symbol", "Bid", "Ask", "LTP", "Volume", "Chg%", "Updates");
        std::printf("--------------------------------------------------------------------------------\n");

        auto top_symbols = cache_.getTopN(20);
        int rows_printed = 0;
        
        for (uint16_t sym : top_symbols) {
            MarketState state = cache_.getSnapshot(sym);
            
            if (first_seen_prices_.find(sym) == first_seen_prices_.end()) {
                if (state.last_traded_price > 0.0) {
                    first_seen_prices_[sym] = state.last_traded_price;
                } else if (state.best_bid > 0.0) {
                    first_seen_prices_[sym] = state.best_bid;
                }
            }

            double first_price = first_seen_prices_[sym];
            double chg_pct = 0.0;
            const char* color = "\033[0m"; // default

            if (first_price > 0.0 && state.last_traded_price > 0.0) {
                chg_pct = ((state.last_traded_price - first_price) / first_price) * 100.0;
                if (state.last_traded_price > first_price) {
                    color = "\033[32m"; // bright green internally mapped via color code escape
                } else if (state.last_traded_price < first_price) {
                    color = "\033[31m"; // red
                }
            }

            std::printf("SYM-%-4u | %10.2f | %10.2f | %s%10.2f\033[0m | %10u | %s%7.2f%%\033[0m | %10lu\n",
                        sym, state.best_bid, state.best_ask, color, state.last_traded_price, 
                        state.last_traded_quantity, color, chg_pct, state.update_count);
            
            rows_printed++;
        }

        // Wipe cascading trailing rows if symbol set physically truncates < 20 limits
        for (; rows_printed < 20; ++rows_printed) {
            std::printf("\033[K\n"); 
        }

        std::printf("\n\033[KStats: %lu Sequence Gaps | Parser Throughput: %lu msg/s\n", 
                    gap_count_.load(std::memory_order_relaxed), delta_msgs * 2);

        std::printf("\033[KPress 'q' to quit, 'r' to reset stats\n");
        
        std::fflush(stdout);

        std::this_thread::sleep_for(std::chrono::milliseconds(500));
    }
}
