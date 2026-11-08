# MP3-PageFaultProfiler

- [Implementation of LKM](#implementation)
- [Case Study](#case-study)

## Implementation

## Case Study
Work user thread pattern:
```txt
1. allocate memory via malloc
2. do 20 iterations, each perfrom n memory access:
    1) if access pattern is random, randomly access 1 byte in the allocated memory 
    2) if access pattern is locality, do random access 20% of the time,
    and do localized access 80% of the time
3. sleep for 1 sec, before enter next iteration(goto 2).
4. free the memory
```
Work user thread is run as:
```txt
./work <memsize in MB> <locality: R for Random or T for Temporal> <# of memory accesses per iteration>
```

### Case Study 1: Thrashing and Locality.
#### Random Access
In this case, two threads are created and runs in parallel, each allocate 1024MB, and both perfrom random access. The first one perfrom 50,000 access per iteration, while the second one perfrom 10,000 access per interation.
```bash
> nice ./work 1024 R 50000 & nice ./work 1024 R 10000 &
```

##### Qemu with 4G Memory
![fault plot](./case_1_work_1_2_old.png)
![cpu unitlization](./case_1_work_1_2_cpu_old.png)

As we can see from the above plot, soft(minor) page fault grows with time, faster in the beginning, and slows down as time pass by.

The hard(major) page fault is near zero(actually 4).

**explanation**:
- **hard page fault**: the hard page fault is nearly zero because the qemu virtual machine has 4GB memory, 2048MB can easily fit in, and not much swapping is happening.
- **soft page fault**:
    1. It still happens beacuse malloc use some kind of **lazy allocation/demand paging**, that a virtual page is not mapped to a physical page until first access.(or mapped to a default zero page, and remap upon write).
    2. The curve grow fast in the beginning, but slower later. That's majorly because the initial accesses are most likely to access untouched pages, as time goes by, the access are more likely to result in a touched page, triggering nothing.
- **cpu utilization curve**: most interesting part,
    1. **process synchronization shift**: at the begining, 2 process perfrom iteration at the same time. However, as one of them have 50K access to perfrom, another just 10K, they gradually drift out of sync. This desynchronization explains why the later part of the CPU chart shows more frequent, scattered, and lower-peak spikes.
    2. **decrease in total cpu utilizaton**: I would explain this as the total time (utime + stime) spent over user program and kernel page fault handling is decreasing, because we have a dropping page fault rate.
    3. **sudden spike in cpu utilizatin**: this can be explained by 1, that that time, two process sync again.

##### Qemu with 1GB Memory
![fault rate](./case_1_work_1_2.png)
![cpu utilization](./case_1_work_1_2_cpu.png)

As we can see from the above plots, soft(minor) page faults grow quickly at first but then flatten out, while hard(major) page faults grow steadily over time.

**explanation**:
- **hard page fault**: the hard page fault grows steadily because the workload requests 2048MB of memory but only 1024MB of physical RAM is available. With a random access pattern, every memory access has roughly a constant chance(50%) of hitting a page evicted to disk, resulting in constant swapping.
- **soft page fault**:
    1. The inital steep climb is standard demand paging as the available 1024MB of physical memory fills up.
    2. The curve sharply flattens once memory is full and the system shifts to hard faults. It continues to grow slightly because of the Linux swap cache (remapping a page before the physical frame is reassigned to another process) and first-time demand paging of untouched pages.
- **decrease in total cpu utilization**: unlike the 4GB case, the severe drops here indicate the system is thrashing. The processes spend most of their time in I/O wait (uninterruptible sleep) waiting for disk reads, rather than completing their work quicker.
- **Completion Time**: longer, from 20s+ to 50s+, can be easily explain by the frequent IO perfromed by kswapd, or hard page faults.

**P.S.**
There is an interesting note about the **total soft page fault number**: ~400K.
If we calculate the number of unique 4KB pages touched by each thread's random access pattern, with:
probability that a specific page is never touched after $k$ accesses across $N$ total pages can be approximated using the formula : $e^{-(k/N)}$.

We will get a result of 396,361, which is very close to 400K!!!!

#### Locality-Based Access
The machine still use 1G memory, but the work user thread are configured as:
```bash
nice ./work 1024 R 50000 & nice ./work 1024 L 10000 &
```
That's one thread perfrom random access, 50K accesses each iteration, and another perfrom locality-based access, 10k accesses each iteration.


