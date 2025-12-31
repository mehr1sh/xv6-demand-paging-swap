#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"
#include "kernel/memstat.h"

// Test dirty bit tracking
int
main(int argc, char *argv[])
{
  printf("test_dirty: Testing dirty bit tracking\n\n");
  
  struct proc_mem_stat *info = (struct proc_mem_stat*)sbrk(sizeof(struct proc_mem_stat));
  if(info == (void*)-1) {
    printf("test_dirty: sbrk failed\n");
    exit(1);
  }
  
  printf("=== Test 1: Allocate pages without writing ===\n");
  
  // Allocate several pages using sbrklazy (not touched yet)
  char *page1 = sbrklazy(4096);
  char *page2 = sbrklazy(4096);
  char *page3 = sbrklazy(4096);
  
  if(page1 == (char*)-1 || page2 == (char*)-1 || page3 == (char*)-1) {
    printf("test_dirty: sbrklazy failed\n");
    exit(1);
  }
  
  printf("Allocated 3 pages (not touched yet)\n");
  
  // Get memory state
  if(memstat(info) < 0) {
    printf("test_dirty: memstat failed\n");
    exit(1);
  }
  
  printf("Total pages: %d, Resident: %d\n", 
         info->num_pages_total, info->num_resident_pages);
  
  printf("\n=== Test 2: Read from pages (should not set dirty) ===\n");
  
  // Read from pages - this should bring them into memory but NOT set dirty
  char val1 = page1[0];
  char val2 = page2[0];
  (void)val1;  // Suppress unused warning
  (void)val2;
  
  printf("Read from page1 and page2\n");
  
  // Get memory state after reads
  if(memstat(info) < 0) {
    printf("test_dirty: memstat failed\n");
    exit(1);
  }
  
  // Check dirty bits for the pages we just read
  uint64 page1_va = (uint64)page1;
  uint64 page2_va = (uint64)page2;
  uint64 page3_va = (uint64)page3;
  
  for(int i = 0; i < info->num_pages_total && i < MAX_PAGES_INFO; i++) {
    if(info->pages[i].state == RESIDENT) {
      if(info->pages[i].va == (page1_va & ~0xFFF)) {
        printf("Page1 (0x%x): state=RESIDENT dirty=%d (should be 0 after read)\n",
               info->pages[i].va, info->pages[i].is_dirty);
      }
      if(info->pages[i].va == (page2_va & ~0xFFF)) {
        printf("Page2 (0x%x): state=RESIDENT dirty=%d (should be 0 after read)\n",
               info->pages[i].va, info->pages[i].is_dirty);
      }
      if(info->pages[i].va == (page3_va & ~0xFFF)) {
        printf("Page3 (0x%x): state=RESIDENT dirty=%d (not accessed yet)\n",
               info->pages[i].va, info->pages[i].is_dirty);
      }
    }
  }
  
  printf("\n=== Test 3: Write to pages (should set dirty) ===\n");
  
  // Write to pages - this SHOULD set dirty bit
  page1[0] = 'A';
  page2[100] = 'B';
  page3[0] = 'C';
  
  printf("Wrote to page1, page2, and page3\n");
  
  // Get memory state after writes
  if(memstat(info) < 0) {
    printf("test_dirty: memstat failed\n");
    exit(1);
  }
  
  // Check dirty bits again
  int test_passed = 1;
  for(int i = 0; i < info->num_pages_total && i < MAX_PAGES_INFO; i++) {
    if(info->pages[i].state == RESIDENT) {
      if(info->pages[i].va == (page1_va & ~0xFFF)) {
        printf("Page1 (0x%x): state=RESIDENT dirty=%d (should be 1 after write)\n",
               info->pages[i].va, info->pages[i].is_dirty);
        if(info->pages[i].is_dirty != 1) {
          printf("  FAIL: Page1 should be dirty after write!\n");
          test_passed = 0;
        }
      }
      if(info->pages[i].va == (page2_va & ~0xFFF)) {
        printf("Page2 (0x%x): state=RESIDENT dirty=%d (should be 1 after write)\n",
               info->pages[i].va, info->pages[i].is_dirty);
        if(info->pages[i].is_dirty != 1) {
          printf("  FAIL: Page2 should be dirty after write!\n");
          test_passed = 0;
        }
      }
      if(info->pages[i].va == (page3_va & ~0xFFF)) {
        printf("Page3 (0x%x): state=RESIDENT dirty=%d (should be 1 after write)\n",
               info->pages[i].va, info->pages[i].is_dirty);
        if(info->pages[i].is_dirty != 1) {
          printf("  FAIL: Page3 should be dirty after write!\n");
          test_passed = 0;
        }
      }
    }
  }
  
  printf("\n=== Test 4: Verify data integrity ===\n");
  
  // Verify the written data
  if(page1[0] == 'A' && page2[100] == 'B' && page3[0] == 'C') {
    printf("Data integrity: PASS (values preserved)\n");
  } else {
    printf("Data integrity: FAIL (values corrupted)\n");
    test_passed = 0;
  }
  
  printf("\n=== Test Results ===\n");
  if(test_passed) {
    printf("test_dirty: PASSED - Dirty bit tracking working correctly\n");
  } else {
    printf("test_dirty: FAILED - Dirty bit tracking not working\n");
  }
  
  exit(0);
}
