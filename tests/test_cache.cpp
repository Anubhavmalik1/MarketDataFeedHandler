#include <gtest/gtest.h>
#include "../src/common/cache.cpp"
#include <thread>
#include <vector>

TEST(CacheTest, UpdateAndSnapshot) {
    SymbolCache cache;
    cache.updateBid(1, 150.5, 100, 1000);
    cache.updateAsk(1, 151.0, 200, 1001);
    cache.updateTrade(1, 150.75, 50, 1002);

    MarketState state = cache.getSnapshot(1);
    EXPECT_DOUBLE_EQ(state.best_bid, 150.5);
    EXPECT_DOUBLE_EQ(state.best_ask, 151.0);
    EXPECT_DOUBLE_EQ(state.last_traded_price, 150.75);
    EXPECT_EQ(state.bid_quantity, 100);
    EXPECT_EQ(state.ask_quantity, 200);
    EXPECT_EQ(state.last_traded_quantity, 50);
}

TEST(CacheTest, ConcurrentSeqlockConsistency) {
    SymbolCache cache;
    std::atomic<bool> running{true};
    
    // Aggressive Writer mapping highly optimized sequences blindly directly across the pipeline continuously
    std::thread writer([&]() {
        for (int i = 0; i < 100000; ++i) {
            double price = 100.0 + (i * 0.001);
            cache.updateAsk(2, price + 1.0, 10, i);
            cache.updateTrade(2, price, 10, i);
            cache.updateBid(2, price - 1.0, 10, i);
        }
        running = false;
    });

    // Validating Reader constraints specifically guaranteeing data torn arrays physically never surface
    std::vector<std::thread> readers;
    std::atomic<int> violations{0};

    for (int i = 0; i < 4; ++i) {
        readers.emplace_back([&]() {
            while (running) {
                MarketState state = cache.getSnapshot(2);
                if (state.update_count > 0) {
                    // Logic invariant explicitly targeting non-torn arrays securely without stalling 
                    if (state.best_bid > state.last_traded_price || state.last_traded_price > state.best_ask) {
                        if (state.best_bid > 0.0 && state.last_traded_price > 0.0 && state.best_ask > 0.0) {
                            violations++;
                        }
                    }
                }
            }
        });
    }

    writer.join();
    for (auto& r : readers) r.join();

    EXPECT_EQ(violations.load(), 0);
}
