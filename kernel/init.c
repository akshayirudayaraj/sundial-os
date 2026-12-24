#include "init.h"
#include "file.h"
#include "limits.h"
#include "elf.h"
#include "memlayout.h"
#include "proc.h"
#include "debug.h"
#include "userprogs.h"
#include "utils.h"
#include "vm/mmu_macros.h"
#include "vm/mmu_regs.h"

const char* boot_programs[] = {"idle", "vtty"};

void init_processes(void) {
  for (uint64 i = 0; i < sizeof(boot_programs) / sizeof(boot_programs[0]); i++) {
    struct proginfo* prog = find_program(boot_programs[i]);
    if (prog == nullptr) {
      panic("init: there is no program called '%s'", boot_programs[i]);
    }
    
    create_proc(prog, -1, &uart_console, &uart_console);
  }

  print_proc_table();
}

struct proc* create_proc(struct proginfo* program, int parent_pid, file_t* fd0, file_t* fd1) {
  struct proc* p = alloc_proc();

  if (p == nullptr) return nullptr;

  if (load_elf_into_proc((struct elf_header*) program->elf_start, p) < 0) {
    p->process_state = UNUSED;
    return nullptr;
  }

  p->shared_state->parent_pid = parent_pid;

  p->shared_state->fd_table[0] = fd0;
  p->shared_state->fd_table[1] = fd1;

  fd0->ref_count++;
  fd1->ref_count++;

  p->shared_state->name = program->name;
  void* next_instruction = (void*) ((struct elf_header*) program->elf_start)->e_entry;
  p->saved_ctx = (context_t*) build_newproc_saved_context(next_instruction, p);
  p->process_state = RUNNABLE;

  p->num_tickets = DEFAULT_TICKETS_SCHEDULER;
  p->stride = STRIDE_CONSTANT / p->num_tickets;

  p->pass = 0;

  return p;
}

struct proc* create_thread_as_proc(void* fn, void* arg) {
  struct proc* p = alloc_thread_as_proc(cur_proc->shared_state->main_thread_pid);

  if (p == nullptr) {
    return nullptr;
  }

  virt_addr_t thread_stack_start = PAGE_ALIGN_DOWN(USER_STACK_TOP - (p->pid + 1) * (USER_STACK_SIZE + PAGE_SIZE) + PAGE_SIZE);
  if (pt_map_va_range_to_fresh_pa_range(p->shared_state->top_level_pt, thread_stack_start,
     DESC_DATA_PAGE_ATTR, USER_STACK_SIZE) < 0) {
    proc_table[p->pid].process_state = UNUSED;
    proc_table[p->pid].shared_state->ref_count--;
    return nullptr;
  }

  p->saved_ctx = (context_t*) build_newproc_saved_context_thread(fn, p, arg);
  p->process_state = RUNNABLE;

  p->num_tickets = DEFAULT_TICKETS_SCHEDULER;
  p->stride = STRIDE_CONSTANT / p->num_tickets;

  p->pass = 0;

  return p;
}