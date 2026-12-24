#include "proc.h"
#include <stdint.h>

#include "compositor.h"
#include "elf.h"
#include "limits.h"
#include "memlayout.h"
#include "mm.h"
#include "pipe.h"
#include "utils.h"
#include "printf.h"
#include "ringbuf.h"
#include "interrupts.h"
#include "file.h"
#include "console.h"
#include "scheduling.h"
#include "syscall.h"
#include "vm/mmu_init.h"
#include "vm/mmu_macros.h"
#include "vm/mmu_switch.h"

struct shared_state shared_states[N_PROC];
struct proc proc_table[N_PROC];
struct proc* cur_proc;

struct proc* alloc_proc() {
  for (int i = 0; i < N_PROC; i++) {
    if (proc_table[i].process_state == UNUSED) {
      memzero(&proc_table[i], sizeof(struct proc));
      memzero(&shared_states[i], sizeof(struct shared_state));

      proc_table[i].shared_state = &shared_states[i];

      proc_table[i].process_state = USED;
      proc_table[i].pid = i;
      proc_table[i].kernel_stack_ptr = KERNEL_PHYS_TO_VIRT(PER_PROC_KERNEL_STACK_START - i * KSTACK_SIZE);
      
      proc_table[i].shared_state->main_thread_pid = proc_table[i].pid;
      proc_table[i].shared_state->ref_count = 1;
      ringbuf_init(&proc_table[i].shared_state->input_buf);
      proc_table[i].shared_state->canvas_location = KERNEL_PHYS_TO_VIRT(CANVASES_BASE + i * CANVAS_SIZE) + sizeof(struct canvas);
      proc_table[i].shared_state->canvas = nullptr;
      proc_table[i].shared_state->window_cell = -1;

      return &proc_table[i];
    }
  }

  return nullptr;
}

struct proc* alloc_thread_as_proc(uint32 main_thread_pid) {
  for (int i = 0; i < N_PROC; i++) {
    if (proc_table[i].process_state == UNUSED) {
      memzero(&proc_table[i], sizeof(struct proc));

      proc_table[i].shared_state = &shared_states[main_thread_pid];
      cur_proc->shared_state->ref_count++;

      proc_table[i].process_state = USED;
      proc_table[i].pid = i;
      proc_table[i].kernel_stack_ptr = KERNEL_PHYS_TO_VIRT(PER_PROC_KERNEL_STACK_START - i * KSTACK_SIZE);

      return &proc_table[i];
    }
  }

  return nullptr;
}

const char* proc_state_name(enum State s) {
  switch (s) {
    case UNUSED: return "UNUSED";
    case USED: return "USED";
    case RUNNABLE: return "RUNNABLE";
    case RUNNING: return "RUNNING";
    case BLOCKED: return "BLOCKED";
    case ZOMBIE: return "ZOMBIE";
  }
  return "?";
}

file_t* get_file_from_fd_number(uint64 fd_number) {
  if (fd_number >= MAX_NUMBER_FDS || cur_proc->shared_state->fd_table[fd_number] == 0) {
    return nullptr;
  }

  return cur_proc->shared_state->fd_table[fd_number];
}

void kill_proc(int pid, bool mark_zombie, int status) {
  // in case worker thread calls, need to teardown main thread pid
  struct proc* p = &proc_table[proc_table[pid].shared_state->main_thread_pid];

  for (int i = 0; i < N_PROC; i++) {
    if (proc_table[i].process_state == UNUSED) {
      continue; // no shared state to read
    }

    if (proc_table[i].shared_state->main_thread_pid == p->pid) {
      proc_table[i].process_state = UNUSED;
    } else if (proc_table[i].shared_state->parent_pid == p->pid &&
        proc_table[i].shared_state->main_thread_pid == proc_table[i].pid) {
      if (proc_table[i].process_state == ZOMBIE) {
        proc_table[i].process_state = UNUSED;
      } else {
        proc_table[i].shared_state->parent_pid = -1;
      }
    }
  }

  p->process_state = (mark_zombie) ? ZOMBIE : UNUSED;

  if (p->pid == foreground_pid) {
    p->shared_state->reads_keyboard = false;

    struct proc* temp_p = p;
    bool found = false;
    while (temp_p->shared_state->parent_pid != -1) {
      if (proc_table[temp_p->shared_state->parent_pid].shared_state->reads_keyboard) {
        foreground_pid = temp_p->shared_state->parent_pid;
        found = true;
        break;
      }
      temp_p = &proc_table[temp_p->shared_state->parent_pid];
    } 
    
    if (!found) {
      next_foreground_pid();
    }
  }

  if (p->shared_state->canvas != nullptr) {
    compositor_erase_window(p->shared_state->window);
    p->shared_state->canvas = nullptr;
  }
  free_window_cell(p);

  for (int i = 0; i < MAX_NUMBER_FDS; i++) {
    if (p->shared_state->fd_table[i] != nullptr) {
      p->shared_state->fd_table[i]->ref_count--;

      if (p->shared_state->fd_table[i]->ref_count == 0) {
        if (p->shared_state->fd_table[i]->resource_type == PIPE_WRITE_END) {
          wakeup(&p->shared_state->fd_table[i]->pipe->read_channel);
        } else if (p->shared_state->fd_table[i]->resource_type == PIPE_READ_END) {
          wakeup(&p->shared_state->fd_table[i]->pipe->write_channel);
        }
      }

      p->shared_state->fd_table[i] = nullptr;
    }
  }

  p->exit_status = status;
  if (p->shared_state->parent_pid != -1) {
    wakeup(&proc_table[p->shared_state->parent_pid]);
  }

  if (cur_proc->pid == pid) {
    mmu_switch_pagetable(mmu_ptr_to_pa(kernel_pagetable));
  }
  pagetable_destroy(p->shared_state->top_level_pt);
  p->shared_state->top_level_pt = nullptr;

  scheduler();
}

void kill_cur_proc(bool mark_zombie, int status) {
  kill_proc(cur_proc->pid, mark_zombie, status);
}

struct canvas* get_canvas(void) {
  return cur_proc->shared_state->canvas;
}

int get_procs(struct proc_info* out, int max) {
  // Mask interrupts so the table cannot change halfway through the copy:
  // the caller gets one consistent snapshot.
  unsigned long flags = disable_interrupts();

  int n = 0;
  for (int i = 0; i < N_PROC && n < max; i++) {
    struct proc* p = &proc_table[i];
    if (p->process_state == UNUSED) continue;

    out[n].pid = p->pid;
    out[n].parent_pid = p->shared_state->parent_pid;
    copy_str(out[n].name, p->shared_state->name, PROC_INFO_NAME_LEN);
    copy_str(out[n].state, proc_state_name(p->process_state), PROC_INFO_STATE_LEN);
    n++;
  }

  restore_interrupts(flags);
  return n;
}

void print_proc_table() {

  printf("Process Table:\n");

  const char *row_format = "| %-8s | %-18s | %-12s | %-18s | %-19s | %-18s |\n";
  printf(row_format, "PID", "NAME", "STATE", "CTX PTR", "WINDOW (x,y wxh)", "CANVAS PIXELS");

  const char *data_format = "| %-8d | %-18s | %-12s | %-10p | %4d,%-4d %4dx%-4d | %-10p |\n";
  const char *no_window_format = "| %-8d | %-18s | %-12s | %-10p | %-19s | %-18s |\n";

  for (int i = 0; i < N_PROC; i++) {
    struct proc* p = &proc_table[i];
    if (p->process_state == UNUSED) continue;

    if (p->shared_state->canvas == nullptr) {
      printf(no_window_format, p->pid, p->shared_state->name, proc_state_name(p->process_state),
        p->saved_ctx, "none", "-");
    } else {
      printf(data_format, p->pid, p->shared_state->name, proc_state_name(p->process_state),
        p->saved_ctx, p->shared_state->window.x, p->shared_state->window.y, p->shared_state->window.width,
        p->shared_state->window.height, p->shared_state->canvas_location);
    }
  }
}