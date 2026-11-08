import sys
import matplotlib.pyplot as plt

def parse_data(filename, hz=1000):
    times = []
    cum_min_flt = []
    cum_maj_flt = []
    cpu_utils = []
    
    start_jiffies = None
    prev_jiffies = None
    
    total_min = 0
    total_maj = 0
    
    with open(filename, 'r') as f:
        for line in f:
            parts = line.strip().split()
            # Skip the final "read X profiled data" line or malformed rows
            if len(parts) != 4 or parts[0] == 'read':
                continue
                
            jiffies, min_flt, maj_flt, cpu_time = map(int, parts)
            
            if start_jiffies is None:
                start_jiffies = jiffies
                prev_jiffies = jiffies
                # Initialize first point at time 0
                times.append(0.0)
                cum_min_flt.append(0)
                cum_maj_flt.append(0)
                cpu_utils.append(0.0)
                continue
                
            # Convert jiffies elapsed to seconds
            elapsed_sec = (jiffies - start_jiffies) / hz
            times.append(elapsed_sec)
            
            # Cumulative faults (Case 1)
            total_min += min_flt
            total_maj += maj_flt
            cum_min_flt.append(total_min)
            cum_maj_flt.append(total_maj)
            
            # CPU Utilization (Case 2)
            # Utilization (%) = (CPU ns / Elapsed ns) * 100
            delta_jiffies = jiffies - prev_jiffies
            if delta_jiffies > 0:
                delta_time_ns = delta_jiffies * (1_000_000_000 / hz)
                util = (cpu_time / delta_time_ns) * 100
            else:
                util = 0.0
            cpu_utils.append(util)
            
            prev_jiffies = jiffies
            
    return times, cum_min_flt, cum_maj_flt, cpu_utils

def plot_case_1(times, min_flt, maj_flt, out_name):
    plt.figure(figsize=(10, 5))
    plt.plot(times, min_flt, label='Minor (Soft) Page Faults')
    plt.plot(times, maj_flt, label='Major (Hard) Page Faults')
    plt.xlabel('Time (seconds)')
    plt.ylabel('Cumulative Page Faults')
    plt.title('Accumulated Page Faults Over Time')
    plt.legend()
    plt.grid(True)
    plt.savefig(out_name)
    plt.close()

def plot_case_2(times, cpu_utils, out_name):
    plt.figure(figsize=(10, 5))
    plt.plot(times, cpu_utils, label='CPU Utilization (%)', color='green')
    plt.xlabel('Time (seconds)')
    plt.ylabel('CPU Utilization (%)')
    plt.title('CPU Utilization Over Time')
    plt.legend()
    plt.grid(True)
    plt.savefig(out_name)
    plt.close()

if __name__ == '__main__':
    if len(sys.argv) < 3:
        print("Usage: python3 plot.py <profile.data> <output_prefix>")
        sys.exit(1)
        
    filename = sys.argv[1]
    prefix = sys.argv[2]
    
    times, min_flt, maj_flt, cpu_utils = parse_data(filename)
    
    plot_case_1(times, min_flt, maj_flt, f"{prefix}_faults.png")
    plot_case_2(times, cpu_utils, f"{prefix}_cpu.png")
    print(f"Generated {prefix}_faults.png and {prefix}_cpu.png")