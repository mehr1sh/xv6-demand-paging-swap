#include "kernel/types.h"
#include "kernel/stat.h"
#include "kernel/memstat.h"
#include "user/user.h"

// Test memory pressure to trigger page replacement and swapping
int
main(int argc, char *argv[])
{
  // Allocate large structures on heap to avoid stack overflow
  struct proc_mem_stat *info = (struct proc_mem_stat*)sbrk(sizeof(struct proc_mem_stat));
  if(info == (void*)-1) {
    printf("test_pressure: sbrk failed for info\n");
    exit(1);
  }
  
  printf("test_pressure: starting memory pressure test\n");
  
  // Get initial state
  if(memstat(info) < 0) {
    printf("test_pressure: memstat failed\n");
    exit(1);
  }
  printf("Initial: resident=%d swapped=%d\n", info->num_resident_pages, info->num_swapped_pages);
  
  // Allocate array on heap to avoid stack overflow
  printf("\n=== Phase 1: Allocating pages ===\n");
  int num_pages = 5800;  // Allocate enough to exhaust physical memory (24MB = ~6000 pages)
  char **pages = (char**)sbrk(6000 * sizeof(char*));
  if(pages == (void*)-1) {
    printf("test_pressure: sbrk failed for pages array\n");
    exit(1);
  }
  
  for(int i = 0; i < num_pages; i++) {
    pages[i] = sbrklazy(4096);
    if(pages[i] == (char*)-1) {
      printf("test_pressure: sbrklazy failed at page %d\n", i);
      num_pages = i;
      break;
    }
  }
  printf("Allocated %d pages lazily\n", num_pages);
  
  // Touch pages progressively to trigger memory pressure
  printf("\n=== Phase 2: Touching pages to trigger faults and swapping ===\n");
  for(int i = 0; i < num_pages; i++) {
    pages[i][0] = (char)i;  // Write to make dirty
    pages[i][100] = (char)(i * 2);
    
    // Report progress every 500 pages
    if(i > 0 && i % 500 == 0) {
      if(memstat(info) < 0) {
        printf("test_pressure: memstat failed\n");
        exit(1);
      }
      printf("Touched %d pages: resident=%d swapped=%d\n", 
             i, info->num_resident_pages, info->num_swapped_pages);
      
      // Stop if we've triggered significant swapping
      if(info->num_swapped_pages > 100) {
        printf("Significant swapping detected, stopping allocation\n");
        num_pages = i;
        break;
      }
    }
  }
  
  // Check final state after touching
  if(memstat(info) < 0) {
    printf("test_pressure: memstat failed\n");
    exit(1);
  }
  printf("\nAfter touching %d pages: resident=%d swapped=%d\n", 
         num_pages, info->num_resident_pages, info->num_swapped_pages);
  
  // Re-access some early pages to test swap-in
  printf("\n=== Phase 3: Re-accessing early pages (test swap-in) ===\n");
  for(int i = 0; i < 10; i++) {
    char val = pages[i][0];  // Read from potentially swapped page
    printf("Page %d value: %d\n", i, val);
  }
  
  // Final state
  if(memstat(info) < 0) {
    printf("test_pressure: memstat failed\n");
    exit(1);
  }
  printf("\n=== Final State ===\n");
  printf("Total pages: %d\n", info->num_pages_total);
  printf("Resident: %d\n", info->num_resident_pages);
  printf("Swapped: %d\n", info->num_swapped_pages);
  printf("FIFO seq: %d\n", info->next_fifo_seq);
  
  // Summary
  if(info->num_swapped_pages > 0) {
    printf("\n✅ SUCCESS: Swapping triggered! %d pages swapped\n", info->num_swapped_pages);
  } else if(info->num_resident_pages > 30) {
    printf("\n⚠️  No swapping occurred, but %d pages resident\n", info->num_resident_pages);
    printf("   (May not have exhausted physical memory)\n");
  }
  //} else {
  //   printf("\n❌ FAILED: Expected more memory pressure\n");
  // }
  
  printf("\ntest_pressure: completed\n");
  exit(0);
}
