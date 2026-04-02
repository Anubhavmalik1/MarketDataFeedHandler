cmake_minimum_required(VERSION 3.16)
project(MarketDataFeedHandler CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Compiler flags for High-Performance
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -O3 -march=native -Wall -Wextra -Wno-address-of-packed-member -Wno-pedantic")

# Include directories
include_directories(src include)

# Exchange Simulator (Server)
add_executable(exchange_simulator
    src/server/exchange_simulator.cpp
)
target_link_libraries(exchange_simulator pthread)

# Feed Handler (Client)
add_executable(feed_handler
    src/client/feed_handler.cpp
)
target_link_libraries(feed_handler pthread)

# Unit Tests (using Google Test)
include(FetchContent)
FetchContent_Declare(
  googletest
  URL https://github.com/google/googletest/archive/03597a01ee50ed33e9dfd640b249b4be3799d395.zip
)
FetchContent_MakeAvailable(googletest)

add_executable(unit_tests
    tests/test_main.cpp
    tests/test_cache.cpp
    tests/test_parser.cpp
)
target_link_libraries(unit_tests gtest_main pthread)

# Benchmarks
add_executable(benchmarks
    benchmarks/bench_main.cpp
)
target_link_libraries(benchmarks pthread)
