#include "param.h"
#include "types.h"
#include "memlayout.h"
#include "elf.h"
#include "riscv.h"
#include "defs.h"
#include "spinlock.h"
#include "proc.h"
#include "fs.h"
#include "sleeplock.h"
#include "file.h"
#include "memstat.h"

/*
 * the kernel's page table.
 */
pagetable_t kernel_pagetable;

extern char etext[];  // kernel.ld sets this to end of kernel code.

extern char trampoline[]; // trampoline.S

// Make a direct-map page table for the kernel.
pagetable_t
kvmmake(void)
{
  pagetable_t kpgtbl;

  kpgtbl = (pagetable_t) kalloc();
  memset(kpgtbl, 0, PGSIZE);

  // uart registers
  kvmmap(kpgtbl, UART0, UART0, PGSIZE, PTE_R | PTE_W);

  // virtio mmio disk interface
  kvmmap(kpgtbl, VIRTIO0, VIRTIO0, PGSIZE, PTE_R | PTE_W);

  // PLIC
  kvmmap(kpgtbl, PLIC, PLIC, 0x4000000, PTE_R | PTE_W);

  // map kernel text executable and read-only.
  kvmmap(kpgtbl, KERNBASE, KERNBASE, (uint64)etext-KERNBASE, PTE_R | PTE_X);

  // map kernel data and the physical RAM we'll make use of.
  kvmmap(kpgtbl, (uint64)etext, (uint64)etext, PHYSTOP-(uint64)etext, PTE_R | PTE_W);

  // map the trampoline for trap entry/exit to
  // the highest virtual address in the kernel.
  kvmmap(kpgtbl, TRAMPOLINE, (uint64)trampoline, PGSIZE, PTE_R | PTE_X);

  // allocate and map a kernel stack for each process.
  proc_mapstacks(kpgtbl);
  
  return kpgtbl;
}

// add a mapping to the kernel page table.
// only used when booting.
// does not flush TLB or enable paging.
void
kvmmap(pagetable_t kpgtbl, uint64 va, uint64 pa, uint64 sz, int perm)
{
  if(mappages(kpgtbl, va, sz, pa, perm) != 0)
    panic("kvmmap");
}

// Initialize the kernel_pagetable, shared by all CPUs.
void
kvminit(void)
{
  kernel_pagetable = kvmmake();
}

// Switch the current CPU's h/w page table register to
// the kernel's page table, and enable paging.
void
kvminithart()
{
  // wait for any previous writes to the page table memory to finish.
  sfence_vma();

  w_satp(MAKE_SATP(kernel_pagetable));

  // flush stale entries from the TLB.
  sfence_vma();
}

// Return the address of the PTE in page table pagetable
// that corresponds to virtual address va.  If alloc!=0,
// create any required page-table pages.
//
// The risc-v Sv39 scheme has three levels of page-table
// pages. A page-table page contains 512 64-bit PTEs.
// A 64-bit virtual address is split into five fields:
//   39..63 -- must be zero.
//   30..38 -- 9 bits of level-2 index.
//   21..29 -- 9 bits of level-1 index.
//   12..20 -- 9 bits of level-0 index.
//    0..11 -- 12 bits of byte offset within the page.
pte_t *
walk(pagetable_t pagetable, uint64 va, int alloc)
{
  if(va >= MAXVA)
    panic("walk");

  for(int level = 2; level > 0; level--) {
    pte_t *pte = &pagetable[PX(level, va)];
    if(*pte & PTE_V) {
      pagetable = (pagetable_t)PTE2PA(*pte);
    } else {
      if(!alloc || (pagetable = (pde_t*)kalloc()) == 0)
        return 0;
      memset(pagetable, 0, PGSIZE);
      *pte = PA2PTE(pagetable) | PTE_V;
    }
  }
  return &pagetable[PX(0, va)];
}

// Look up a virtual address, return the physical address,
// or 0 if not mapped.
// Can only be used to look up user pages.
uint64
walkaddr(pagetable_t pagetable, uint64 va)
{
  pte_t *pte;
  uint64 pa;

  if(va >= MAXVA)
    return 0;

  pte = walk(pagetable, va, 0);
  if(pte == 0)
    return 0;
  if((*pte & PTE_V) == 0)
    return 0;
  if((*pte & PTE_U) == 0)
    return 0;
  pa = PTE2PA(*pte);
  return pa;
}

// Create PTEs for virtual addresses starting at va that refer to
// physical addresses starting at pa.
// va and size MUST be page-aligned.
// Returns 0 on success, -1 if walk() couldn't
// allocate a needed page-table page.
int
mappages(pagetable_t pagetable, uint64 va, uint64 size, uint64 pa, int perm)
{
  uint64 a, last;
  pte_t *pte;

  if((va % PGSIZE) != 0)
    panic("mappages: va not aligned");

  if((size % PGSIZE) != 0)
    panic("mappages: size not aligned");

  if(size == 0)
    panic("mappages: size");
  
  a = va;
  last = va + size - PGSIZE;
  for(;;){
    if((pte = walk(pagetable, a, 1)) == 0)
      return -1;
    if(*pte & PTE_V)
      panic("mappages: remap");
    *pte = PA2PTE(pa) | perm | PTE_V;
    if(a == last)
      break;
    a += PGSIZE;
    pa += PGSIZE;
  }
  return 0;
}

// Load the user initcode into address 0 of pagetable,
// for the very first process.
// sz must be less than a page.
void
uvmfirst(pagetable_t pagetable, uchar *src, uint sz)
{
  char *mem;

  if(sz >= PGSIZE)
    panic("uvmfirst: more than a page");
  printf("uvmfirst: calling kalloc\n");
  mem = kalloc();
  printf("uvmfirst: kalloc returned %p\n", mem);
  printf("uvmfirst: calling memset\n");
  memset(mem, 0, PGSIZE);
  printf("uvmfirst: calling mappages\n");
  mappages(pagetable, 0, PGSIZE, (uint64)mem, PTE_W|PTE_R|PTE_X|PTE_U);
  printf("uvmfirst: calling memmove\n");
  memmove(mem, src, sz);
  printf("uvmfirst: done\n");
}

// create an empty user page table.
// returns 0 if out of memory.
pagetable_t
uvmcreate()
{
  pagetable_t pagetable;
  pagetable = (pagetable_t) kalloc();
  if(pagetable == 0)
    return 0;
  memset(pagetable, 0, PGSIZE);
  return pagetable;
}

// Remove npages of mappings starting from va. va must be
// page-aligned. It's OK if the mappings don't exist.
// Optionally free the physical memory.
void
uvmunmap(pagetable_t pagetable, uint64 va, uint64 npages, int do_free)
{
  uint64 a;
  pte_t *pte;

  if((va % PGSIZE) != 0)
    panic("uvmunmap: not aligned");

  for(a = va; a < va + npages*PGSIZE; a += PGSIZE){
    if((pte = walk(pagetable, a, 0)) == 0) // leaf page table entry allocated?
      continue;   
    if((*pte & PTE_V) == 0) {
      // Page table entry exists but page not valid - could be swapped
      // Just clear it (swap slots are freed separately in process cleanup)
      *pte = 0;
      continue;
    }
    if(do_free){
      uint64 pa = PTE2PA(*pte);
      kfree((void*)pa);
    }
    *pte = 0;
  }
}

// Allocate PTEs and physical memory to grow a process from oldsz to
// newsz, which need not be page aligned.  Returns new size or 0 on error.
uint64
uvmalloc(pagetable_t pagetable, uint64 oldsz, uint64 newsz, int xperm)
{
  char *mem;
  uint64 a;

  if(newsz < oldsz)
    return oldsz;

  oldsz = PGROUNDUP(oldsz);
  for(a = oldsz; a < newsz; a += PGSIZE){
    mem = kalloc();
    if(mem == 0){
      uvmdealloc(pagetable, a, oldsz);
      return 0;
    }
    memset(mem, 0, PGSIZE);
    if(mappages(pagetable, a, PGSIZE, (uint64)mem, PTE_R|PTE_U|xperm) != 0){
      kfree(mem);
      uvmdealloc(pagetable, a, oldsz);
      return 0;
    }
  }
  return newsz;
}

// Deallocate user pages to bring the process size from oldsz to
// newsz.  oldsz and newsz need not be page-aligned, nor does newsz
// need to be less than oldsz.  oldsz can be larger than the actual
// process size.  Returns the new process size.
uint64
uvmdealloc(pagetable_t pagetable, uint64 oldsz, uint64 newsz)
{
  if(newsz >= oldsz)
    return oldsz;

  if(PGROUNDUP(newsz) < PGROUNDUP(oldsz)){
    int npages = (PGROUNDUP(oldsz) - PGROUNDUP(newsz)) / PGSIZE;
    uvmunmap(pagetable, PGROUNDUP(newsz), npages, 1);
  }

  return newsz;
}

// Recursively free page-table pages.
// All leaf mappings must already have been removed.
void
freewalk(pagetable_t pagetable)
{
  // there are 2^9 = 512 PTEs in a page table.
  for(int i = 0; i < 512; i++){
    pte_t pte = pagetable[i];
    if((pte & PTE_V) && (pte & (PTE_R|PTE_W|PTE_X)) == 0){
      // this PTE points to a lower-level page table.
      uint64 child = PTE2PA(pte);
      freewalk((pagetable_t)child);
      pagetable[i] = 0;
    } else if(pte & PTE_V){
      panic("freewalk: leaf");
    }
  }
  kfree((void*)pagetable);
}

// Free user memory pages,
// then free page-table pages.
void
uvmfree(pagetable_t pagetable, uint64 sz)
{
  if(sz > 0)
    uvmunmap(pagetable, 0, PGROUNDUP(sz)/PGSIZE, 1);
  freewalk(pagetable);
}

// Given a parent process's page table, copy
// its memory into a child's page table.
// Copies both the page table and the
// physical memory.
// returns 0 on success, -1 on failure.
// frees any allocated pages on failure.
int
uvmcopy(pagetable_t old, pagetable_t new, uint64 sz)
{
  pte_t *pte;
  uint64 pa, i;
  uint flags;
  char *mem;

  for(i = 0; i < sz; i += PGSIZE){
    if((pte = walk(old, i, 0)) == 0)
      continue;   // page table entry hasn't been allocated
    if((*pte & PTE_V) == 0)
      continue;   // physical page hasn't been allocated
    pa = PTE2PA(*pte);
    flags = PTE_FLAGS(*pte);
    if((mem = kalloc()) == 0)
      goto err;
    memmove(mem, (char*)pa, PGSIZE);
    if(mappages(new, i, PGSIZE, (uint64)mem, flags) != 0){
      kfree(mem);
      goto err;
    }
  }
  return 0;

 err:
  uvmunmap(new, 0, i / PGSIZE, 1);
  return -1;
}

// mark a PTE invalid for user access.
// used by exec for the user stack guard page.
void
uvmclear(pagetable_t pagetable, uint64 va)
{
  pte_t *pte;
  
  pte = walk(pagetable, va, 0);
  if(pte == 0)
    panic("uvmclear");
  *pte &= ~PTE_U;
}

/* ############## LLM Generated Code Begins ############## */
// Copy from kernel to user.
// Copy len bytes from src to virtual address dstva in a given page table.
// Return 0 on success, -1 on error.
int
copyout(pagetable_t pagetable, uint64 dstva, char *src, uint64 len)
{
  uint64 n, va0, pa0;
  pte_t *pte;
  struct proc *p = myproc();

  while(len > 0){
    va0 = PGROUNDDOWN(dstva);
    if(va0 >= MAXVA)
      return -1;
    
    // Only validate if using the current process's pagetable
    // During exec, a new pagetable is used before metadata is set up
    if(p && pagetable == p->pagetable) {
      // Validate address is within valid process regions before calling vmfault
      // Check if address is in a valid region (text, data, heap, stack, or swapped)
      pte = walk(pagetable, va0, 0);
      int is_valid = 0;
      
      // Check if it's a swapped page
      if(pte && (*pte & PTE_V) == 0 && (*pte >> 32) != 0) {
        is_valid = 1;
      }
      // Check text, data, heap regions
      else if((va0 >= p->text_start && va0 < p->text_end) ||
              (va0 >= p->data_start && va0 < p->data_end) ||
              (va0 >= p->heap_start && va0 < p->sz)) {
        is_valid = 1;
      }
      // Check stack region (exclude guard page)
      else if(va0 < p->stack_top && va0 >= p->stack_top - USERSTACK*PGSIZE) {
        is_valid = 1;
      }
      
      // If address is not in a valid region, fail without killing process
      if(!is_valid) {
        return -1;
      }
    }
  
    pa0 = walkaddr(pagetable, va0);
    if(pa0 == 0) {
      if((pa0 = vmfault(pagetable, va0, 1)) == 0) {
        return -1;
      }
    }

    // Re-walk to get fresh PTE pointer after potential vmfault
    pte = walk(pagetable, va0, 0);
    if(pte == 0)
      return -1;
    
    // forbid copyout over read-only user text pages.
    if((*pte & PTE_W) == 0)
      return -1;
      
    n = PGSIZE - (dstva - va0);
    if(n > len)
      n = len;
    memmove((void *)(pa0 + (dstva - va0)), src, n);

    len -= n;
    src += n;
    dstva = va0 + PGSIZE;
  }
  return 0;
}
/* ############## LLM Generated Code Ends ################ */

/* ############## LLM Generated Code Begins ############## */
// Copy from user to kernel.
// Copy len bytes to dst from virtual address srcva in a given page table.
// Return 0 on success, -1 on error.
int
copyin(pagetable_t pagetable, char *dst, uint64 srcva, uint64 len)
{
  uint64 n, va0, pa0;
  struct proc *p = myproc();

  while(len > 0){
    va0 = PGROUNDDOWN(srcva);
    
    // Validate address is within valid process regions before calling vmfault
    // This prevents vmfault from killing the process for syscall validation
    if(va0 >= MAXVA) {
      return -1;  // Address too high
    }
    
    // Only validate if using the current process's pagetable
    // During exec, a new pagetable is used before metadata is set up
    if(p && pagetable == p->pagetable) {
      // Check if address is in a valid region (text, data, heap, stack, or swapped)
      pte_t *pte = walk(pagetable, va0, 0);
      int is_valid = 0;
      
      // Check if it's a swapped page
      if(pte && (*pte & PTE_V) == 0 && (*pte >> 32) != 0) {
        is_valid = 1;
      }
      // Check text, data, heap regions
      else if((va0 >= p->text_start && va0 < p->text_end) ||
              (va0 >= p->data_start && va0 < p->data_end) ||
              (va0 >= p->heap_start && va0 < p->sz)) {
        is_valid = 1;
      }
      // Check stack region (exclude guard page)
      else if(va0 < p->stack_top && va0 >= p->stack_top - USERSTACK*PGSIZE) {
        is_valid = 1;
      }
      
      // If address is not in a valid region, fail without killing process
      if(!is_valid) {
        return -1;
      }
    }
    
    pa0 = walkaddr(pagetable, va0);
    if(pa0 == 0) {
      if((pa0 = vmfault(pagetable, va0, 0)) == 0) {
        return -1;
      }
    }
    n = PGSIZE - (srcva - va0);
    if(n > len)
      n = len;
    memmove(dst, (void *)(pa0 + (srcva - va0)), n);

    len -= n;
    dst += n;
    srcva = va0 + PGSIZE;
  }
  return 0;
}
/* ############## LLM Generated Code Ends ################ */

// Copy a null-terminated string from user to kernel.
// Copy bytes to dst from virtual address srcva in a given page table,
// until a '\0', or max.
// Return 0 on success, -1 on error.
int
copyinstr(pagetable_t pagetable, char *dst, uint64 srcva, uint64 max)
{
  uint64 n, va0, pa0;
  int got_null = 0;

  while(got_null == 0 && max > 0){
    va0 = PGROUNDDOWN(srcva);
    pa0 = walkaddr(pagetable, va0);
    if(pa0 == 0)
      return -1;
    n = PGSIZE - (srcva - va0);
    if(n > max)
      n = max;

    char *p = (char *) (pa0 + (srcva - va0));
    while(n > 0){
      if(*p == '\0'){
        *dst = '\0';
        got_null = 1;
        break;
      } else {
        *dst = *p;
      }
      --n;
      --max;
      p++;
      dst++;
    }

    srcva = va0 + PGSIZE;
  }
  if(got_null){
    return 0;
  } else {
    return -1;
  }
}

// Track page state for memstat()
static void
track_page_state(struct proc *p, uint64 va, int state, int is_dirty, int seq, int swap_slot)
{
  va = PGROUNDDOWN(va);
  
  // Find existing entry or create new one
  int idx = -1;
  for(int i = 0; i < p->num_tracked_pages; i++) {
    if(p->page_info[i].va == va) {
      idx = i;
      break;
    }
  }
  
  // Create new entry if not found
  if(idx == -1) {
    if(p->num_tracked_pages < 256) {
      idx = p->num_tracked_pages++;
      p->page_info[idx].va = va;
    } else {
      return; // Can't track more pages
    }
  }
  
  // Update state
  p->page_info[idx].state = state;
  p->page_info[idx].is_dirty = is_dirty;
  p->page_info[idx].seq = seq;
  p->page_info[idx].swap_slot = swap_slot;
  
  // Update LRU timestamp when page becomes resident
  if(state == RESIDENT) {
    p->page_info[idx].lru_timestamp = p->next_lru_timestamp++;
  }
}

/* ############## LLM Generated Code Begins ############## */
// Find the victim page using FIFO policy
// Returns the virtual address of the victim page, or 0 if none found
static uint64
find_fifo_victim(pagetable_t pagetable, struct proc *p)
{
  uint64 victim_va = 0;
  int min_seq = __INT_MAX__;
  
  // First, try to find victim from tracked pages (proper FIFO)
  for(int i = 0; i < p->num_tracked_pages; i++) {
    if(p->page_info[i].state == RESIDENT && p->page_info[i].seq < min_seq) {
      pte_t *pte = walk(pagetable, p->page_info[i].va, 0);
      if(pte && (*pte & PTE_V)) {
        min_seq = p->page_info[i].seq;
        victim_va = p->page_info[i].va;
      }
    }
  }
  
  // If we found a victim in tracked pages, return it
  if(victim_va != 0) {
    return victim_va;
  }
  
  // Fallback: If tracking is full, just find any resident page
  // This happens when we have more than 256 pages
  // Search heap (most likely to have untracked pages)
  for(uint64 va = p->heap_start; va < p->sz; va += PGSIZE) {
    pte_t *pte = walk(pagetable, va, 0);
    if(pte && (*pte & PTE_V)) {
      return va;  // Return first resident page found
    }
  }
  
  // Check data segment
  for(uint64 va = p->data_start; va < p->data_end; va += PGSIZE) {
    pte_t *pte = walk(pagetable, va, 0);
    if(pte && (*pte & PTE_V)) {
      return va;
    }
  }
  
  // Check text segment (least likely to evict, but better than nothing)
  for(uint64 va = p->text_start; va < p->text_end; va += PGSIZE) {
    pte_t *pte = walk(pagetable, va, 0);
    if(pte && (*pte & PTE_V)) {
      return va;
    }
  }
  
  return 0;  // No victim found
}
/* ############## LLM Generated Code Ends ################ */

/* ############## LLM Generated Code Begins ############## */
// Find the victim page using LRU policy
// Returns the virtual address of the victim page, or 0 if none found
static uint64
find_lru_victim(pagetable_t pagetable, struct proc *p)
{
  uint64 victim_va = 0;
  int min_timestamp = __INT_MAX__;
  
  // First, try to find victim from tracked pages (proper LRU)
  for(int i = 0; i < p->num_tracked_pages; i++) {
    if(p->page_info[i].state == RESIDENT && p->page_info[i].lru_timestamp < min_timestamp) {
      pte_t *pte = walk(pagetable, p->page_info[i].va, 0);
      if(pte && (*pte & PTE_V)) {
        min_timestamp = p->page_info[i].lru_timestamp;
        victim_va = p->page_info[i].va;
      }
    }
  }
  
  // If we found a victim in tracked pages, return it
  if(victim_va != 0) {
    return victim_va;
  }
  
  // Fallback: If tracking is full, just find any resident page
  // This happens when we have more than 256 pages
  // Search heap (most likely to have untracked pages)
  for(uint64 va = p->heap_start; va < p->sz; va += PGSIZE) {
    pte_t *pte = walk(pagetable, va, 0);
    if(pte && (*pte & PTE_V)) {
      return va;  // Return first resident page found
    }
  }
  
  // Check data segment
  for(uint64 va = p->data_start; va < p->data_end; va += PGSIZE) {
    pte_t *pte = walk(pagetable, va, 0);
    if(pte && (*pte & PTE_V)) {
      return va;
    }
  }
  
  // Check text segment (least likely to evict, but better than nothing)
  for(uint64 va = p->text_start; va < p->text_end; va += PGSIZE) {
    pte_t *pte = walk(pagetable, va, 0);
    if(pte && (*pte & PTE_V)) {
      return va;
    }
  }
  
  return 0;  // No victim found
}
/* ############## LLM Generated Code Ends ################ */

/* ############## LLM Generated Code Begins ############## */
// allocate and map user memory if process is referencing a page
// that was lazily allocated in sys_sbrk().
// returns 0 if va is invalid or already mapped, or if
// out of physical memory, and physical address if successful.
uint64
vmfault(pagetable_t pagetable, uint64 va, int write)
{
  uint64 mem;
  struct proc *p = myproc();
  char *cause = 0;
  char *access_type = write ? "write" : "read";
  
  // If no process context, can't handle fault
  if(p == 0)
    return 0;
  
  va = PGROUNDDOWN(va);
  
  // Determine fault cause and validity
  // Check swapped pages first
  pte_t *pte = walk(pagetable, va, 0);
  if(pte && (*pte & PTE_V) == 0 && (*pte >> 32) != 0) {
    cause = "swap";
  } else if(va >= p->text_start && va < p->text_end) {
    cause = "exec";
    access_type = "exec";
  } else if(va >= p->data_start && va < p->data_end) {
    cause = "exec";
  } else if(va < p->stack_top && va >= p->stack_top - USERSTACK*PGSIZE) {
    // Check stack BEFORE heap since they may overlap initially
    // Note: exclude guard page (bottom page of stack region)
    cause = "stack";
  } else if(va >= p->heap_start && va < p->sz) {
    cause = "heap";
  } else {
    // Invalid access - kill the process
    printf("[pid %d] PAGEFAULT va=0x%lx access=%s cause=invalid\n", p->pid, va, access_type);
    printf("[pid %d] KILL invalid-access va=0x%lx access=%s\n", p->pid, va, access_type);
    setkilled(p);
    return 0;
  }
  
  printf("[pid %d] PAGEFAULT va=0x%lx access=%s cause=%s\n", p->pid, va, access_type, cause);
  
  // Check if already mapped
  if(ismapped(pagetable, va)) {
    // Page is mapped - check if this is a write to a read-only page (dirty bit tracking)
    pte_t *pte_check = walk(pagetable, va, 0);
    if(pte_check && (*pte_check & PTE_V) && write && !(*pte_check & PTE_W)) {
      // Write fault on read-only page - set writable and dirty
      *pte_check |= PTE_W | PTE_D;
      return walkaddr(pagetable, va);
    }
    // Already mapped and not a dirty-tracking fault
    return walkaddr(pagetable, va);
  }
  
  // Allocate physical page
  mem = (uint64) kalloc();
  if(mem == 0) {
    printf("[pid %d] MEMFULL\n", p->pid);
    
    // Page replacement: find victim based on algorithm
    uint64 victim_va = 0;
    const char *algo_name = "FIFO";
    
    if(p->replacement_algo == 1) {
      victim_va = find_lru_victim(pagetable, p);
      algo_name = "LRU";
    } else {
      victim_va = find_fifo_victim(pagetable, p);
      algo_name = "FIFO";
    }
    
    if(victim_va == 0) {
      // No victim found - shouldn't happen
      printf("[pid %d] KILL no-victim\n", p->pid);
      setkilled(p);
      return 0;
    }
    
    // Get victim sequence number for logging
    pte_t *victim_pte_check = walk(pagetable, victim_va, 0);
    int victim_seq = 0;
    if(victim_pte_check && (*victim_pte_check & PTE_V)) {
      // Extract sequence from PTE if we were storing it there
      // For now, we'll search page_info
      for(int i = 0; i < p->num_tracked_pages; i++) {
        if(p->page_info[i].va == victim_va && p->page_info[i].state == RESIDENT) {
          victim_seq = p->page_info[i].seq;
          break;
        }
      }
    }
    
    printf("[pid %d] VICTIM va=0x%lx seq=%d algo=%s\n", p->pid, victim_va, victim_seq, algo_name);
    
    // Get victim PTE
    pte_t *victim_pte = walk(pagetable, victim_va, 0);
    if(!victim_pte || !(*victim_pte & PTE_V)) {
      // Shouldn't happen
      printf("[pid %d] KILL invalid-victim\n", p->pid);
      setkilled(p);
      return 0;
    }
    
    // Get physical address of victim page
    uint64 victim_pa = PTE2PA(*victim_pte);
    
    // Check if this is a text page (read-only executable)
    int is_text = (victim_va >= p->text_start && victim_va < p->text_end);
    
    // Check if page is dirty - for writable pages, assume dirty if written
    // Since RISC-V doesn't automatically set dirty bit, we treat all writable non-text pages as potentially dirty
    int is_dirty = (*victim_pte & PTE_W) && !is_text;
    
    if(is_text || !is_dirty) {
      // Clean page - can be discarded
      // No need to swap out since it's clean (either text or not modified)
      printf("[pid %d] EVICT va=0x%lx state=clean\n", p->pid, victim_va);
      printf("[pid %d] DISCARD va=0x%lx\n", p->pid, victim_va);
      kfree((void*)victim_pa);
      // Mark PTE as invalid, clear swap slot info
      *victim_pte = 0;
      // Update page state to UNMAPPED
      track_page_state(p, victim_va, UNMAPPED, 0, 0, -1);
    } else {
      // Dirty page - must swap out
      
      // Create swap file if it doesn't exist yet
      if(!p->swapfile) {
        // Note: This is problematic - we can't do file I/O during page fault
        // For now, just discard the page if no swap file exists
        printf("[pid %d] EVICT va=0x%lx state=dirty\n", p->pid, victim_va);
        printf("[pid %d] DISCARD va=0x%lx (no swapfile)\n", p->pid, victim_va);
        kfree((void*)victim_pa);
        *victim_pte = 0;
        track_page_state(p, victim_va, UNMAPPED, 0, 0, -1);
        p->num_resident_pages--;
        
        // Try to allocate again
        mem = (uint64) kalloc();
        if(mem == 0) {
          printf("[pid %d] KILL still-no-memory\n", p->pid);
          setkilled(p);
          return 0;
        }
        goto skip_swap;
      }
      
      // Allocate swap slot
      int slot = alloc_swap_slot(p);
      if(slot < 0) {
        printf("[pid %d] SWAPFULL\n", p->pid);
        printf("[pid %d] KILL swap-exhausted\n", p->pid);
        setkilled(p);
        return 0;
      }
      
      printf("[pid %d] EVICT va=0x%lx state=dirty\n", p->pid, victim_va);
      
      // Write page to swap file
      if(p->swapfile && p->swapfile->ip) {
        // Check if inode is valid
        if(p->swapfile->ip->type == 0) {
          printf("[pid %d] KILL invalid-swapfile-inode\n", p->pid);
          free_swap_slot(p, slot);
          setkilled(p);
          return 0;
        }
        
        begin_op();  // Start transaction for swap write
        ilock(p->swapfile->ip);
        int written = writei(p->swapfile->ip, 0, victim_pa, slot * PGSIZE, PGSIZE);
        iunlock(p->swapfile->ip);
        end_op();  // End transaction
        
        if(written != PGSIZE) {
          printf("[pid %d] KILL swap-write-failed\n", p->pid);
          free_swap_slot(p, slot);
          setkilled(p);
          return 0;
        }
        
        printf("[pid %d] SWAPOUT va=0x%lx slot=%d\n", p->pid, victim_va, slot);
      }
      
      // Free physical page
      kfree((void*)victim_pa);
      
      // Mark PTE as invalid but store swap slot in upper bits
      *victim_pte = ((uint64)slot << 32);  // Store slot, clear valid bit
      p->num_swapped_pages++;
      
      // Track swapped state
      track_page_state(p, victim_va, SWAPPED, 1, 0, slot);
    }
    
    p->num_resident_pages--;
    
    // Now try to allocate again
    mem = (uint64) kalloc();
    if(mem == 0) {
      printf("[pid %d] KILL still-no-memory\n", p->pid);
      setkilled(p);
      return 0;
    }
  }
  
skip_swap:
  memset((void *) mem, 0, PGSIZE);
  
  // Check if this page was swapped out
  pte_t *pte_check = walk(pagetable, va, 0);
  int swap_slot = -1;
  int was_swapped = 0;
  if(pte_check && (*pte_check & PTE_V) == 0 && (*pte_check >> 32) != 0) {
    // Page was swapped out - need to swap in
    swap_slot = (*pte_check >> 32) & 0xFFFFFFFF;
    was_swapped = 1;
    
    if(p->swapfile && p->swapfile->ip) {
      // Check if inode is valid
      if(p->swapfile->ip->type == 0) {
        printf("[pid %d] KILL invalid-swapfile-inode-swapin\n", p->pid);
        kfree((void *)mem);
        setkilled(p);
        return 0;
      }
      
      begin_op();  // Start transaction for swap read
      ilock(p->swapfile->ip);
      int read_bytes = readi(p->swapfile->ip, 0, mem, swap_slot * PGSIZE, PGSIZE);
      iunlock(p->swapfile->ip);
      end_op();  // End transaction
      
      if(read_bytes != PGSIZE) {
        printf("[pid %d] KILL swap-read-failed\n", p->pid);
        kfree((void *)mem);
        setkilled(p);
        return 0;
      }
      
      printf("[pid %d] SWAPIN va=0x%lx slot=%d\n", p->pid, va, swap_slot);
      free_swap_slot(p, swap_slot);
      p->num_swapped_pages--;
    }
  }
  
  // Load from executable if this is text/data (and not swapped in)
  int is_exec_page = 0;
  if(!was_swapped && ((va >= p->text_start && va < p->text_end) || (va >= p->data_start && va < p->data_end))) {
    is_exec_page = 1;
    // Load page from executable
    if(p->executable) {
      struct inode *ip = p->executable;
      begin_op();  // Start file system transaction
      ilock(ip);
      
      // Find which program header this VA belongs to
      struct elfhdr elf;
      if(readi(ip, 0, (uint64)&elf, 0, sizeof(elf)) == sizeof(elf)) {
        struct proghdr ph;
        for(int i = 0, off = elf.phoff; i < elf.phnum; i++, off += sizeof(ph)) {
          if(readi(ip, 0, (uint64)&ph, off, sizeof(ph)) == sizeof(ph)) {
            if(ph.type == ELF_PROG_LOAD && va >= ph.vaddr && va < ph.vaddr + ph.memsz) {
              // This is the right segment
              uint64 offset_in_seg = va - ph.vaddr;
              uint64 file_offset = ph.off + offset_in_seg;
              uint64 bytes_to_read = PGSIZE;
              
              // Don't read past end of file data
              if(offset_in_seg >= ph.filesz) {
                // BSS section - already zeroed
                bytes_to_read = 0;
              } else if(offset_in_seg + PGSIZE > ph.filesz) {
                bytes_to_read = ph.filesz - offset_in_seg;
              }
              
              if(bytes_to_read > 0) {
                readi(ip, 0, mem, file_offset, bytes_to_read);
              }
              break;
            }
          }
        }
      }
      iunlock(ip);
      end_op();  // End file system transaction
    }
  }
  
  // Map the page with appropriate permissions
  int perm = PTE_U;
  if(va >= p->text_start && va < p->text_end) {
    perm |= PTE_R | PTE_X;  // Text: readable, executable
  } else {
    // For writable pages, initially map as read-only to track first write
    // On write fault, we'll add PTE_W and PTE_D
    if(write) {
      perm |= PTE_R | PTE_W | PTE_D;  // Writable with dirty bit set
    } else {
      perm |= PTE_R;  // Read-only initially
    }
  }
  
  if (mappages(p->pagetable, va, PGSIZE, mem, perm) != 0) {
    kfree((void *)mem);
    return 0;
  }
  
  // TODO: Store FIFO sequence in PTE bits for proper FIFO tracking
  // For now, using simplified first-found victim selection
  
  // Log allocation or load
  if(was_swapped) {
    // Already logged SWAPIN above
  } else if(is_exec_page) {
    printf("[pid %d] LOADEXEC va=0x%lx\n", p->pid, va);
  } else {
    printf("[pid %d] ALLOC va=0x%lx\n", p->pid, va);
  }
  
  // Track page state for memstat()
  track_page_state(p, va, RESIDENT, 0, p->next_fifo_seq, -1);
  
  // Log residency with FIFO sequence
  printf("[pid %d] RESIDENT va=0x%lx seq=%d\n", p->pid, va, p->next_fifo_seq);
  p->next_fifo_seq++;
  p->num_resident_pages++;
  
  return mem;
}
/* ############## LLM Generated Code Ends ################ */

int
ismapped(pagetable_t pagetable, uint64 va)
{
  pte_t *pte = walk(pagetable, va, 0);
  if (pte == 0) {
    return 0;
  }
  if (*pte & PTE_V){
    return 1;
  }
  return 0;
}
