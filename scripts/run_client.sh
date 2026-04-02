#!/bin/bash
set -e
echo "Starting Low-Latency Feed Handler Client..."
cd $(dirname "$0")/../build
./feed_handler
