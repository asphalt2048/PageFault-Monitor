import sys
import matplotlib.pyplot as plt

def get_total_utilization(filename, hz=1000):
    start_jiffies = None
    end_jiffies = None
    total_cpu_time = 0
    
    with open(filename, 'r') as f:
        for line in f:
            parts = line.strip().split()
            # Skip the final "read X profiled data" line or malformed rows
            if len(parts) != 4 or parts[0] == 'read':
                continue
            
            jiffies, min_flt, maj_flt, cpu_time = map(int, parts)
            
            if start_jiffies is None:
                start_jiffies = jiffies
            
            end_jiffies = jiffies
            total_cpu_time += cpu_time
            
    if start_jiffies is None or end_jiffies is None or start_jiffies == end_jiffies:
        return 0.0
        
    # Total elapsed real time in nanoseconds
    delta_jiffies = end_jiffies - start_jiffies
    elapsed_ns = delta_jiffies * (1_000_000_000 / hz)
    
    # Total Utilization (%)
    return (total_cpu_time / elapsed_ns) * 100

def plot_multiprogramming(worker_counts, utilizations, out_name):
    plt.figure(figsize=(8, 5))
    plt.plot(worker_counts, utilizations, marker='o', linestyle='-', color='red')
    plt.xlabel('Degree of Multiprogramming (Number of Workers)')
    plt.ylabel('Total CPU Utilization (%)')
    plt.title('CPU Utilization vs. Multiprogramming (Thrashing Curve)')
    plt.grid(True)
    plt.xticks(worker_counts)
    plt.savefig(out_name)
    plt.close()

if __name__ == '__main__':
    # The worker counts requested by the assignment
    worker_counts = [5, 11, 16, 20, 22]
    utilizations = []
    
    for n in worker_counts:
        filename = f"profile_{n}.data"
        try:
            util = get_total_utilization(filename)
            utilizations.append(util)
            print(f"Workers: {n} -> Utilization: {util:.2f}%")
        except FileNotFoundError:
            print(f"Warning: {filename} not found. Skipping.")
            utilizations.append(0.0)
            
    plot_multiprogramming(worker_counts, utilizations, 'case_2.png')
    print("Generated case_2.png")