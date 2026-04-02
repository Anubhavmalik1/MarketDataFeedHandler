#!/bin/bash
set -e
echo "Building project from source..."
cd $(dirname "$0")/..

rm -rf build || true
mkdir -p build
cd build
cmake ..
make -j4
echo "Build complete."
