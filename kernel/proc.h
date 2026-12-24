#ifndef _PROC_H
#define _PROC_H

#include "types.h"
#include "constant.h"
#include "limits.h"
#include "ringbuf.h"
#include "drivers/fb.h"
#include "file.h"
#include "vm/mmu_map.h"

#include <stdbool.h>

#define MAX_NUMBER_FDS 256

enum State {
  UNUSED,
  USED,
  RUNNABLE,
  RUNNING,
  BLOCKED,
  ZOMBIE,
};

typedef struct context {
  _Alignas(16) uintptr_t fp; // forcing 16-byte alignment in the struct
  uintptr_t lr;
  uintptr_t gp_registers[NUM_GP_REGISTERS];
  uintptr_t pc; 
  uintptr_t pstate;
  uintptr_t proc_stack_ptr;
  uintptr_t fpcr;
  uintptr_t fpsr;
  uint128 fp_registers[NUM_FP_REGISTERS];
} context_t;

struct rect {
  int x;
  int y;
  int width;
  int height;
};

struct proc {
  struct shared_state* shared_state;
  enum State process_state;
  int pid;

  context_t* saved_ctx;
  uintptr_t kernel_stack_ptr;
  
  int exit_status;

  // blocking
  void* blocked_on;

  // for stride scheduler
  int stride;
  int num_tickets;
  uint64 pass;
  uint64 run_start;
  uint64 cpu_ticks;

  // graphics
  bool waits_for_vsync;
};

struct shared_state {
  int32 ref_count;

  char* name;
  int parent_pid;
  int main_thread_pid;

  virt_addr_t heap_start;
  virt_addr_t heap_break;

  pagetable_t top_level_pt;

  file_t* fd_table[MAX_NUMBER_FDS];

  // graphics
  struct rect window;
  struct canvas* canvas;
  int window_cell; 
  uintptr_t canvas_location;

  // keyboard i/o
  ringbuf_t input_buf;
  bool reads_keyboard;
};

struct proc* alloc_proc();
struct proc* alloc_thread_as_proc(uint32 main_thread_pid);

void print_proc_table();

// What user programs may learn about one process (see get_procs). Only
// copies of kernel data: no pointers into the kernel. Keep in sync by hand
// with user/lib/u_common.h.
#define PROC_INFO_NAME_LEN 16
#define PROC_INFO_STATE_LEN 12

struct proc_info {
  int pid;
  int parent_pid;
  char name[PROC_INFO_NAME_LEN];    // NUL-terminated, cut short if too long
  char state[PROC_INFO_STATE_LEN];  // e.g. "RUNNABLE", NUL-terminated
};

// Fill out[0..max) with one entry per process in use, in table order, and
// return how many were filled.
int get_procs(struct proc_info* out, int max);

const char* proc_state_name(enum State s);

file_t* get_file_from_fd_number(uint64 fd_number);

void kill_proc(int pid, bool mark_zombie, int status);
void kill_cur_proc(bool mark_zombie, int status);

// The calling process's canvas, or NULL if it has no window.
struct canvas* get_canvas(void);

extern struct shared_state shared_states[N_PROC];
extern struct proc proc_table[N_PROC];
extern struct proc* cur_proc;

#endif // _PROC_H