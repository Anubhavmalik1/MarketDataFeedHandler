#!/bin/bash
# Run unit tests for market data feed handler
cd $(dirname "$0")/..
if [ ! -f build/unit_tests ]; then
    echo "Tests not built. Running build.sh first..."
    ./scripts/build.sh
fi

./build/unit_tests
