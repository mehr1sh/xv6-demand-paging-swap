# XV6 Demand Paging and Swapping Implementation

XV6 operating system extended with demand paging, FIFO page replacement, per-process swap management, and memstat system call for memory state inspection.

## Quick Start

This project implements lazy memory allocation where processes do not get physical pages until they actually access them. When memory runs out, the oldest resident page (FIFO) is evicted to a per-process swap file on disk.

## Core Features

Demand Paging: Pages are allocated only when first accessed by a process, not during exec() or sbrk()

Page Fault Handling: 
- Text/data pages loaded from executable on demand
- Heap pages allocated zero-filled
- Stack pages allocated one page below stack pointer
- Invalid accesses terminate the process

FIFO Page Replacement: When memory is full, the oldest resident page (lowest sequence number) is evicted from the faulting process

Per-Process Swapping:
- Each process has private swap file /pgswpPID
- Maximum 1024 pages (4MB) per process
- Dirty pages written to swap, clean pages discarded
- Pages reloaded from swap on subsequent faults

memstat() System Call: Query detailed memory state including resident/swapped pages, dirty flags, and FIFO sequence numbers

Comprehensive Logging: All operations logged in exact PagedOut Inc. format to console

## Prerequisites

- Linux/Ubuntu system
- QEMU for XV6 emulation
- gcc, make, standard build tools
- libcrypt development headers (for XV6)

## Setup Instructions

Clone official XV6:
```
git clone git://gitee.com/mit-pdos/xv6-public.git xv6-pagedout
cd xv6-pagedout
```

Copy modified kernel files:
```
cp path/to/your/memstat.h kernel/
# Copy other modified kernel files to kernel/ directory
```

Build and run:
```
make clean
make qemu
```

Exit QEMU: Press Ctrl+A followed by X

## Key Implementation Components

### 1. Demand Paging

exec() does not pre-allocate pages - virtual address space is unmapped initially

sbrk() only updates proc->sz, no physical allocation happens

Page faults trigger lazy allocation:
- PAGEFAULT logged with access type and cause
- ALLOC for heap/stack zero-filled pages
- LOADEXEC for text/data from executable
- SWAPIN for previously evicted pages
- RESIDENT logged with FIFO sequence number after allocation

### 2. Page Replacement (FIFO)

Triggered only when kalloc() fails (memory exhausted)

Each process maintains resident set with per-process FIFO sequence numbers

Victim selection: process evicts its own oldest resident page

MEMFULL logged when memory pressure triggers replacement

VICTIM logged with page address and sequence number

EVICT logged as clean (discarded) or dirty (written to swap)

### 3. Per-Process Swapping

Swap file: /pgswp[PID] created on exec(), deleted on exit

Clean pages discarded (DISCARD logged)

Dirty pages written to swap (SWAPOUT logged with slot number)

Swapped pages reloaded on fault (SWAPIN logged with slot and address)

Swap slots freed after reload to allow reuse

Maximum capacity 1024 pages; process terminates if full (SWAPFULL logged)

### 4. memstat() System Call

Provides detailed memory state:
```
struct proc_mem_stat {
  int pid;
  int num_pages_total;
  int num_resident_pages;
  int num_swapped_pages;
  int next_fifo_seq;
  struct page_stat pages[MAX_PAGES_INFO];
};
```

Tracks virtual address, state (unmapped/resident/swapped), dirty flag, sequence number, and swap slot

Critical for grading - must be implemented and report consistent data

## Exact Logging Formats

All logs follow these formats exactly:

Process Initialization:
```
[pid X] INIT-LAZYMAP text=[0xA,0xB) data=[0xC,0xD) heap_start=0xE stack_top=0xF
```

Page Fault (always first):
```
[pid X] PAGEFAULT va=0xV access=<read|write|exec> cause=<heap|stack|exec|swap>
```

Bringing Page Resident:
```
[pid X] ALLOC va=0xV
[pid X] LOADEXEC va=0xV
[pid X] SWAPIN va=0xV slot=N
[pid X] RESIDENT va=0xV seq=S
```

Memory Full and Replacement:
```
[pid X] MEMFULL
[pid X] VICTIM va=0xV seq=S algo=FIFO
[pid X] EVICT va=0xV state=<clean|dirty>
[pid X] DISCARD va=0xV
[pid X] SWAPOUT va=0xV slot=N
```

Invalid Access and Swap Failures:
```
[pid X] KILL invalid-access va=0xV access=<read|write|exec>
[pid X] SWAPFULL
[pid X] KILL swap-exhausted
```

Process Exit Cleanup:
```
[pid X] SWAPCLEANUP freed_slots=K
```

## Event Flow Guarantees

Every page fault follows exact sequences:

Normal Allocation: PAGEFAULT -> ALLOC -> RESIDENT
Executable Load: PAGEFAULT -> LOADEXEC -> RESIDENT
Swap Reload: PAGEFAULT -> SWAPIN -> RESIDENT
Replacement: PAGEFAULT -> MEMFULL -> VICTIM -> EVICT -> [DISCARD|SWAPOUT] -> [ALLOC|LOADEXEC|SWAPIN] -> RESIDENT
Invalid Access: PAGEFAULT -> KILL invalid-access
Swap Exhaustion: PAGEFAULT -> MEMFULL -> VICTIM -> EVICT -> SWAPFULL -> KILL swap-exhausted

## Testing

Run standard XV6 test programs to observe paging behavior:
```
$ forktest     # Tests multiple processes and memory pressure
$ usertests    # Comprehensive functionality tests
```

Expected output shows exact page fault logs matching PagedOut Inc. format

Test with memory pressure by running compute-intensive programs

Verify memstat syscall returns accurate data with a test program

## File Structure

xv6-pagedout/
- kernel/memstat.h: Memory statistics data structures
- kernel/vm.c: Virtual memory and paging implementation
- kernel/proc.c: Process management with page tracking
- kernel/proc.h: Process struct with paging fields
- kernel/defs.h: Function declarations
- Makefile: Build configuration
- Modified source files: Your demand paging implementation

## Important Notes

All logging must be exact - no extra text or deviations from format specification

memstat() syscall is mandatory - missing it results in zero marks for entire Part A

Bookkeeping must be consistent with logging - memstat() must report truthful state

Test with actual memory pressure using forktest or custom load programs

Verify logs match exactly before submission

## Design Decisions

FIFO replacement chosen for simplicity and correctness

Per-process swap files ensure isolation and prevent cross-process interference

Lazy allocation with copy-on-write would require additional complexity (not required)

Dirty bit tracking via software simpler than hardware approach

Sequence numbers monotonically increase to handle wraparound correctly

## Bonus: Custom Page Replacement Algorithm

Implement an alternative replacement policy and document:

Algorithm description and how it differs from FIFO

Design rationale and trade-offs vs FIFO

Implementation details for victim selection and edge cases

Logging using MEMFULL, VICTIM (with algorithm identifier), and EVICT

## Troubleshooting

Build errors with XV6: Verify gcc version and kernel headers installed

QEMU not starting: Install qemu-system-x86_64 package

Log format mismatches: Compare character-by-character with specification

memstat returning wrong values: Check bookkeeping in page allocation/eviction

Swap file issues: Verify disk space, file creation during exec(), proper cleanup

## References

XV6 Documentation: https://pdos.csail.mit.edu/6.1810/2023/xv6-book-riscv-rev3.pdf

Operating Systems Concepts - Paging and Swapping chapters

Linux VM Subsystem documentation for reference implementation patterns


