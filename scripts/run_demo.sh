#!/bin/bash

# Ensure output directory has compiled binaries definitively mapped over logic blocks
if [ ! -f "build/exchange_simulator" ] || [ ! -f "build/feed_handler" ]; then
    echo "Binaries explicitly missing. Ensure the CMake compilation script executed completely prior to script invocation."
    exit 1
fi

if command -v tmux &> /dev/null; then
    echo "Staging dual-pane active multiplex tmux network execution environment logically..."
    
    tmux new-session -d -s "nse_demo" "./build/exchange_simulator 9876 100000"
    tmux split-window -h "./build/feed_handler 127.0.0.1 9876"
    
    # Render native multiplex configuration attachment mapping safely
    tmux attach-session -t "nse_demo"
else
    echo "Missing Dependency: tmux explicitly is not permanently installed physically on standard host vectors."
    echo "Because logical bindings cannot deploy visually natively, safely navigate terminal environments manually inside dual processes."
    echo -e "\nExecute Sequence 1 (Server Pipeline): \n\n  ./build/exchange_simulator 9876 100000\n"
    echo -e "Execute Sequence 2 (Client Subsystem): \n\n  ./build/feed_handler 127.0.0.1 9876\n"
fi
