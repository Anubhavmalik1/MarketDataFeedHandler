#!/bin/bash

export_csv="latency_output.csv"

# Build project natively constraints
echo "Compiling Framework..."
cd build || exit 1
make -j4
cd ..

echo "Starting high-frequency broadcast server natively..."
./build/exchange_simulator 9876 100000 &
SERVER_PID=$!

sleep 1

echo "Bootstrapping Feed Handler Client (Recording 30s CSV Latency Matrix)..."
timeout 30 ./build/feed_handler 127.0.0.1 9876 --export-csv $export_csv

echo "Terminating synthetic backend nodes..."
kill $SERVER_PID

echo "Extracting Percentiles from Latency CSV Profile:"
if [ -f "$export_csv" ]; then
    # Read p50, p99, p999. In the CSV we have cumulative_pct. 
    # Use awk to find the buckets
    awk -F',' 'NR>1 { 
        if ($4 >= 50.0 && p50 == "") p50 = $2 
        if ($4 >= 99.0 && p99 == "") p99 = $2 
        if ($4 >= 99.9 && p999 == "") p999 = $2 
    } END { 
        print "P50 Latency: " p50 " ns"
        print "P99 Latency: " p99 " ns"
        print "P99.9 Latency: " p999 " ns"
    }' $export_csv
else
    echo "Latency CSV File not generated."
fi
