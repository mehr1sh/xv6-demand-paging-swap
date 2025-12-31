#include "kernel/types.h"
#include "kernel/stat.h"
#include "kernel/memstat.h"
#include "user/user.h"

int
main(int argc, char *argv[])
{
  struct proc_mem_stat info;
  
  printf("test_memstat: testing memstat syscall\n");
  
  // Get initial stats
  if(memstat(&info) < 0) {
    printf("test_memstat: memstat syscall failed\n");
    exit(1);
  }
  
  printf("Initial: resident=%d swapped=%d\n", info.num_resident_pages, info.num_swapped_pages);
  
  // Allocate some memory lazily
  char *p = sbrklazy(4096 * 10);  // Lazily allocate 10 pages
  if(p == (char*)-1) {
    printf("test_memstat: sbrklazy failed\n");
    exit(1);
  }
  
  // Touch the pages to trigger faults
  for(int i = 0; i < 10; i++) {
    p[i * 4096] = i;
  }
  
  // Get stats again
  if(memstat(&info) < 0) {
    printf("test_memstat: memstat syscall failed\n");
    exit(1);
  }
  
  printf("After allocation: resident=%d swapped=%d\n", info.num_resident_pages, info.num_swapped_pages);
  
  if(info.num_resident_pages >= 10) {
    printf("test_memstat: PASSED (resident pages increased)\n");
  } else {
    printf("test_memstat: FAILED (expected resident >= 10, got %d)\n", info.num_resident_pages);
  }
  
  exit(0);
}
