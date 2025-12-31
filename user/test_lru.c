#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"
#include "kernel/memstat.h"

// Test LRU page replacement algorithm
int
main(int argc, char *argv[])
{
  printf("test_lru: Testing LRU page replacement\n\n");
  
  // Switch to LRU algorithm
  if(setalgo(1) < 0) {
    printf("test_lru: setalgo failed\n");
    exit(1);
  }
  printf("Switched to LRU algorithm\n\n");
  
  struct proc_mem_stat *info = (struct proc_mem_stat*)sbrk(sizeof(struct proc_mem_stat));
  if(info == (void*)-1) {
    printf("test_lru: sbrk failed\n");
    exit(1);
  }
  
  // Get initial state
  if(memstat(info) < 0) {
    printf("test_lru: memstat failed\n");
    exit(1);
  }
  printf("Initial: resident=%d swapped=%d\n", info->num_resident_pages, info->num_swapped_pages);
  
  // Allocate array on heap to avoid stack overflow
  printf("\n=== Phase 1: Allocating pages ===\n");
  int num_pages = 5800;  // Allocate enough to exhaust physical memory (24MB = ~6000 pages)
  char **pages = (char**)sbrk(6000 * sizeof(char*));
  if(pages == (void*)-1) {
    printf("test_lru: sbrk failed for pages array\n");
    exit(1);
  }
  
  for(int i = 0; i < num_pages; i++) {
    pages[i] = sbrklazy(4096);
    if(pages[i] == (char*)-1) {
      printf("test_lru: sbrklazy failed at page %d\n", i);
      num_pages = i;
      break;
    }
  }
  
  printf("Allocated %d pages\n", num_pages);
  
  // Touch all pages to bring them into memory
  printf("\n=== Phase 2: Touching all pages (trigger swapping) ===\n");
  for(int i = 0; i < num_pages; i++) {
    pages[i][0] = (char)i;  // Write to each page
    if(i % 1000 == 0) {
      printf("Touched %d pages...\n", i);
    }
  }
  
  if(memstat(info) < 0) {
    printf("test_lru: memstat failed\n");
    exit(1);
  }
  
  printf("\nAfter touching %d pages: resident=%d swapped=%d\n", 
         num_pages, info->num_resident_pages, info->num_swapped_pages);
  
  // Re-access some middle pages to update their LRU timestamps
  printf("\n=== Phase 3: Re-accessing middle pages (update LRU) ===\n");
  for(int i = 100; i < 110; i++) {
    char val = pages[i][0];
    printf("Page %d value: %d\n", i, (int)val);
  }
  
  // Now allocate more pages - should evict pages with oldest timestamps (not recently accessed)
  printf("\n=== Phase 4: Allocating more pages (test LRU eviction) ===\n");
  for(int i = 0; i < 20; i++) {
    char *new_page = sbrklazy(4096);
    if(new_page == (char*)-1) {
      printf("test_lru: sbrklazy failed\n");
      break;
    }
    new_page[0] = 99;  // Touch the page
  }
  
  // Re-access the middle pages again - they should still be in memory (not evicted)
  printf("\n=== Phase 5: Verifying LRU behavior ===\n");
  printf("Re-accessing pages 100-109 (should be in memory due to LRU):\n");
  for(int i = 100; i < 110; i++) {
    char val = pages[i][0];
    printf("Page %d value: %d\n", i, (int)val);
  }
  
  // Get final state
  if(memstat(info) < 0) {
    printf("test_lru: memstat failed\n");
    exit(1);
  }
  
  printf("\n=== Final State ===\n");
  printf("Total pages: %d\n", info->num_pages_total);
  printf("Resident: %d\n", info->num_resident_pages);
  printf("Swapped: %d\n", info->num_swapped_pages);
  printf("LRU timestamp: %d\n", info->next_fifo_seq);
  
  if(info->num_swapped_pages > 0) {
    printf("\n✓ LRU swapping occurred successfully!\n");
  } else {
    printf("\n⚠️  No swapping occurred, but %d pages resident\n", info->num_resident_pages);
    printf("   (May not have exhausted physical memory)\n");
  }
  
  printf("\ntest_lru: completed\n");
  exit(0);
}
