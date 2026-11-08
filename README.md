# MP3-PageFaultProfiler

- [Implementation of LKM](#implementation)
- [Case Study](#case-study)

## Implementation of LKM
The implementation of 
- task registeraton/deregisteraion
- /proc file write and read callback
Are very similar to previous MP, so this readme will skip those.

### vmalloc
[Ref](https://kernel-internals.org/mm/vmalloc/)

Majority of kernel address space is mapped linearly to physical address. This is often called 'direct mapping' region. This have many benefit:
- you can use a huge page for that region, since it's contiguous
- fewer TLB flush, as it can be mapped once and never unmapped
- kernel can do quick VA->PA translation without walking PT.

When kernel needs a big region of memory, and it's hard to find such big contiguous region, vmalloc comes in.

vmalloc() allocates memory that is contiguous in virtual address space but may be backed by non-contiguous physical pages. This makes it suitable for large allocations where physical contiguity isn't required.

Internally, vmalloc region is managed in a very similar way as how process address space is managed(`mm_struct + vm_area_struct`), with `vm_struct` and `vmap_area`. More reading on this can be found on [here](https://www.kernel.org/doc/gorman/html/understand/understand007.html).

Base on that, we can notice a few important implementation details in this MP:
1. **remap_pfn_range for each single page**: the physical pages in vmalloc are not contiguous, so we can't map the user's PT entries directly to a range of contiguous pfn, instead we must map each physical page individually.
2. **set PG_RESERVED**: vmalloced memory can be swapped, remappe, etc. When we have hardcoded its pfn user's PT(`remap_pfn_range`), we want the pfn to never change again. 
> When PG_RESERVED is set, must clear it before `vfree()`.

### Character Device Driver
[Ref](https://linux-kernel-labs.github.io/refs/heads/master/labs/device_drivers.html)

In Linux, almost everything is abstracted as a file. A character device provides a mechanism for user-space programs to interact with kernel modules as if they were interacting with a standard byte-stream file. This abstraction allows standard system calls (like `open`, `read`, `write`, and `mmap`) to route directly into custom kernel code.

The standard sequence of setting up a character device driver in this MP is:
1. **Register the device numbers**: call `register_chrdev_region()` to reserve a specific Major number (e.g., 423) and Minor number (e.g., 0). This tells the kernel which numbers this specific module will control.
2. **Initialize the cdev structure**: call `cdev_init()` to link the driver's custom `file_operations` struct (which contains our custom `mmap`, `open`, and `release` callbacks) to the module's `cdev` object.
3. **Add the device to the system**: call `cdev_add()` to officially insert the initialized `cdev` into the kernel's `cdev_map`, making it live and ready to intercept requests.
4. **Expose to user space**: use the `mknod` command in the user-space terminal to create the actual file node tied to the registered Major/Minor numbers. Once created, the monitor program can successfully open and `mmap` the shared memory buffer.

**P.S.**
Internally, the routing is handled by the VFS. The translation from a user-space file operation to a kernel module function relies on a few key data structures interacting:
- `dentry` (Directory Entry): resolves the user-space file path (e.g., the `node` file) to its underlying `inode`. You need this when user "open" a file with its file path
- `inode`: represents the physical device file and stores the device's unique **Major and Minor numbers**.
- `cdev_map`: a kernel hash table that maps device numbers to their corresponding `cdev` (character device) structures.
- `file`: an object created dynamically when a process opens the device. The kernel uses the `inode`'s device numbers to look up the `cdev` in the `cdev_map`, extracts the driver's custom `file_operations`, and assigns them to the `file` object so subsequent calls (like `mmap`) hit the driver directly.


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
![fault plot](./plot/case_1_work_1_2_old.png)
![cpu unitlization](./plot/case_1_work_1_2_cpu_old.png)

As we can see from the above plot, soft(minor) page fault grows with time, faster in the beginning, and slows down as time pass by.

The hard(major) page fault is near zero(actually 4).

**Explanation**:
- **hard page fault**: the hard page fault is nearly zero because the qemu virtual machine has 4GB memory, 2048MB can easily fit in, and not much swapping is happening.
- **soft page fault**:
    1. It still happens beacuse malloc use some kind of **lazy allocation/demand paging**, that a virtual page is not mapped to a physical page until first access.(or mapped to a default zero page, and remap upon write).
    2. The curve grow fast in the beginning, but slower later. That's majorly because the initial accesses are most likely to access untouched pages, as time goes by, the access are more likely to result in a touched page, triggering nothing.
- **cpu utilization curve**: most interesting part,
    1. **process synchronization shift**: at the begining, 2 process perfrom iteration at the same time. However, as one of them have 50K access to perfrom, another just 10K, they gradually drift out of sync. This desynchronization explains why the later part of the CPU chart shows more frequent, scattered, and lower-peak spikes.
    2. **decrease in total cpu utilizaton**: I would explain this as the total time (utime + stime) spent over user program and kernel page fault handling is decreasing, because we have a dropping page fault rate.
    3. **sudden spike in cpu utilizatin**: this can be explained by 1, that that time, two process sync again.

##### Qemu with 1GB Memory
![fault rate](./plot/case_1_work_1_2.png)
![cpu utilization](./plot/case_1_work_1_2_cpu.png)

As we can see from the above plots, soft(minor) page faults grow quickly at first but then flatten out, while hard(major) page faults grow steadily over time.

**Explanation**:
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
**Qemu is booted with `MEMORY=1024`(1GB) for this case**.

The machine still use 1G memory, but the work user thread are configured as:
```bash
nice ./work 1024 R 50000 & nice ./work 1024 L 10000 &
```
That's one thread perfrom random access, 50K accesses each iteration, and another perfrom locality-based access, 10k accesses each iteration.

![fault rate](./plot/case_1_work_3_4.png)
![cpu utilization](./plot/case_1_work_3_4_cpu.png)

**Explanation**:
- **hard page fault**: the hard page fault grows much slower compared to the pure random case. Because the temporal thread frequently re-accesses the same pages, Linux's **swapping policy**(likely MGLRU for this kernel) keeps these actively used pages in RAM. This means subsequent accesses are far more likely to be memory hits, drastically reducing the need to read from disk and lessening the eviction workload when memory is under pressure.
- **soft page fault**:
    1. The total number of soft page faults drops from approximately 400,000 down to around 300,000.
    2. Because the temporal access pattern is highly localized, the thread touches a significantly smaller number of unique pages overall. This results in less initial demand paging needed to map new virtual pages.
- **completion time**: the total completion time decreases from over 50 seconds to roughly 35 seconds. By keeping the working set in RAM and avoiding costly disk I/O, the processes spend less time in uninterruptible sleep and complete their memory access iterations much faster.

**P.S. Theoretical limits of 100% Locality:**
If the second thread were to perform 100% sequential local accesses instead of an 80/20 split, the system would likely experience **zero hard faults** and completely avoid thrashing, despite still allocating 2048MB of virtual memory in a 1024MB RAM environment. 

Because the thread accesses memory strictly 1 byte at a time, its 200,000 total accesses (10,000 accesses × 20 iterations) would only touch about 49 unique 4KB pages. Thanks to demand paging, the kernel only allocates physical frames for touched pages, meaning the thread's 1024MB virtual allocation would consume less than 200KB of physical RAM. Combined with the pure random thread (which touches ~1001MB), the total physical memory demanded would safely fit within the 1024MB limit, bypassing swap entirely.

### Case Study 2. Multiprogramming
**Qemu is booted with 4GB memory for this part**.

In this case, we analyze the CPU utilization as a function of the degree of multiprogramming. The following parameters are used for the work process 5. We will use N instances of the work process 5 for this study.

```txt
Work process 5: 200MB Memory, Random Locality Access, and 10,000 accesses per iteration
```

![cpu utilization over work number](./plot/case_2.png).

As shown in the plot, CPU utilization increases as the number of workers grows to 16, but drops when the number of workers reaches 20 and 22.

**Explanation**:
- **utilization growth**: as N increases from 5 to 16, the total memory demanded (1000MB to 3200MB) easily fits within the 4GB of physical RAM. The system can schedule more concurrent work without hitting disk I/O bottlenecks, causing utilization to grow steadily.
- **thrashing cliff**: when N reaches 20 (4000MB) and 22 (4400MB), the total requested memory, combined with OS overhead, hits the physical RAM limit. The system is forced into heavy swapping, causing processes to spend their cycles blocked in uninterruptible sleep waiting for I/O, which immediately drives active CPU utilization down.
- **low overall utilization**: the total CPU utilization is quite low (peaking near 8%) because every process explicitly sleeps for 1 second after each iteration, keeping the CPU mostly idle.

