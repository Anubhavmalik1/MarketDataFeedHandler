#!/bin/bash
set -e
echo "Starting Exchange Simulator TCP Server..."
cd $(dirname "$0")/../build
./exchange_simulator 9876
