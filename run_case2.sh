#!/bin/bash
MEM_SIZE=200
LOCALITY="R"
ACCESSES=10000

WORKERS=(5 11 16 20 22)

# hide the LKM printings 
dmesg -n 1

for N in "${WORKERS[@]}"; do
    echo "======================================"
    echo "Running test with $N workers..."
    
    # Spawn N workers in the background
    for ((i=1; i<=N; i++)); do
        nice ./work $MEM_SIZE $LOCALITY $ACCESSES &
    done
    
    # 'wait' pauses the script until all background background jobs finish
    wait
    
    echo "All $N workers finished. Extracting data..."
    
    ./monitor > profile_${N}.data
    
    echo "Data saved to profile_${N}.data"
    
    sleep 5
done

echo "All Case Study 2 data collected! You can now run the Python plot script."

# reset dmesg level
dmesg -n 7