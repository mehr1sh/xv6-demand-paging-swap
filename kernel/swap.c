#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "riscv.h"
#include "spinlock.h"
#include "proc.h"
#include "defs.h"
#include "sleeplock.h"
#include "fs.h"
#include "file.h"
#include "fcntl.h"
#include "stat.h"

// Create a swap file for a process
struct file*  
create_swapfile(int pid)
{
  char path[32];
  struct inode *ip;
  struct file *f;
  
  // Create swap file path: /pgswpXXXXX (5-digit zero-padded PID)
  path[0] = '/';
  path[1] = 'p';
  path[2] = 'g';
  path[3] = 's';
  path[4] = 'w';
  path[5] = 'p';
  
  // Convert pid to 5-digit zero-padded string
  path[6] = '0' + ((pid / 10000) % 10);
  path[7] = '0' + ((pid / 1000) % 10);
  path[8] = '0' + ((pid / 100) % 10);
  path[9] = '0' + ((pid / 10) % 10);
  path[10] = '0' + (pid % 10);
  path[11] = 0;
  
  // Create the file (caller must handle begin_op/end_op)
  ip = create(path, T_FILE, 0, 0);
  if(ip == 0) {
    return 0;
  }
  
  // Allocate file structure
  f = filealloc();
  if(f == 0) {
    iunlockput(ip);
    return 0;
  }
  
  f->type = FD_INODE;
  f->off = 0;
  f->ip = ip;
  f->readable = 1;
  f->writable = 1;
  
  iunlock(ip);
  
  return f;
}

void
delete_swapfile(struct file *f)
{
  if(f == 0)
    return;
  
  // Get the inode
  struct inode *ip = f->ip;
  if(ip == 0) {
    fileclose(f);
    return;
  }
  
  // Unlink the file from directory
  begin_op();
  ilock(ip);
  
  // Truncate file to free blocks
  itrunc(ip);
  ip->nlink = 0;
  iupdate(ip);
  
  iunlock(ip);
  end_op();
  
  // Close the file
  fileclose(f);
}

int
alloc_swap_slot(struct proc *p)
{
  // Linear probe for a free slot
  for (int i = 0; i < (int)(sizeof(p->swap_slots)/sizeof(p->swap_slots[0])); i++) {
    int idx = (p->next_swap_slot + i) % (int)(sizeof(p->swap_slots)/sizeof(p->swap_slots[0]));
    if (p->swap_slots[idx] == -1) {
      p->swap_slots[idx] = 1; // mark used
      p->next_swap_slot = (idx + 1) % (int)(sizeof(p->swap_slots)/sizeof(p->swap_slots[0]));
      return idx;
    }
  }
  return -1; // no free slot
}

void
free_swap_slot(struct proc *p, int slot)
{
  if (slot >= 0 && slot < (int)(sizeof(p->swap_slots)/sizeof(p->swap_slots[0]))) {
    p->swap_slots[slot] = -1;
  }
}
