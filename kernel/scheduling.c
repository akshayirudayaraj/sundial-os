#include "scheduling.h"

#include "proc.h"
#include "utils.h"
#include "context.h"
#include "drivers/timer.h"
#include "printf.h"
#include "interrupts.h"
#include "debug.h"
#include "constant.h"
#include "vm/mmu_macros.h"
#include "vm/mmu_switch.h"

extern uint64 stats_start;

[[noreturn]] void handle_yield(context_t* context) {
  cur_proc->saved_ctx = context;
  yield();
}

[[noreturn]] void yield() {
  if (cur_proc->process_state != BLOCKED) {
    cur_proc->process_state = RUNNABLE;
    // check_usage_and_halt_after_time_s(10);
  }

  uint64 time_elapsed_ticks = get_cur_num_ticks() - cur_proc->run_start;
  cur_proc->pass += cur_proc->stride * time_elapsed_ticks;
  cur_proc->cpu_ticks += time_elapsed_ticks;

  scheduler();
}

[[noreturn]] void scheduler() {
  resume(pick_next_stride());
}

[[noreturn]] void resume(struct proc* p) {
  cur_proc = p;
  p->process_state = RUNNING;
  p->run_start = get_cur_num_ticks();
  mmu_switch_pagetable(mmu_ptr_to_pa(p->shared_state->top_level_pt));
  restore_context(p->saved_ctx);
}

struct proc* pick_next_round_robin() { // outdated
  int cur_pid = cur_proc->pid;

  for (int i = cur_pid + 1, counter = 0; 
        counter < N_PROC; 
        i++, counter++) {
    i %= N_PROC;
    if (proc_table[i].process_state == RUNNABLE) {
      return &proc_table[i];
    }
  }

  panic("No runnable processes found by scheduling algorithm");
}

struct proc* pick_next_stride() {
  int min_pass_pid = 0; // idle process as default 
  uint64 min_pass = __UINT64_MAX__; // sentinel 

  for (int i = 1; i < N_PROC; i++) { // ties extremely rare so it's fine to not round robin
                                      // skipping checking the idle process - it's only a fallback
    if (proc_table[i].process_state == RUNNABLE && proc_table[i].pass < min_pass) {
      min_pass_pid = i;
      min_pass = proc_table[i].pass;
    }
  }

  return &proc_table[min_pass_pid];
}

void block(void* chan) {
  CHECK(cur_proc->process_state == RUNNING);

  cur_proc->blocked_on = chan;
  cur_proc->process_state = BLOCKED;
  yield_entry();
}

void wakeup(void* chan) {
  for (int i = 0; i < N_PROC; i++) {
    if (proc_table[i].blocked_on == chan && proc_table[i].process_state == BLOCKED) {
      proc_table[i].process_state = RUNNABLE;
    }
  }
}

[[noreturn]] void halt(void) {
  disable_interrupts();
  for (;;) {
    __asm__ volatile("wfi");   // sleep the core until something wakes it
  }
}

void print_cpu_usage_table() {
  uint64 freq = timer_get_freq();

  // share is relative to the CPU time all processes got together
  uint64 total_cpu_ticks = 0;
  for (int i = 0; i < N_PROC; i++) {
    if (proc_table[i].process_state != UNUSED) {
      total_cpu_ticks += proc_table[i].cpu_ticks;
    }
  }

  printf("CPU Usage Table:\r\n");

  printf("| %-4s | %-12s | %-7s | %-13s | %-13s |\r\n",
    "PID", "NAME", "TICKETS", "CPU TIME (ms)", "CPU SHARE (%)");

  for (int i = 0; i < N_PROC; i++) {
    struct proc* p = &proc_table[i];
    if (p->process_state == UNUSED) continue;

    uint64 cpu_time_ms = p->cpu_ticks * 1000 / freq;
    uint64 share_tenths = total_cpu_ticks == 0 ? 0 
                            : p->cpu_ticks * 1000 / total_cpu_ticks;

    printf("| %-4d | %-12s | %-7d | %-13lu | %9lu.%lu   |\r\n",
      p->pid, p->shared_state->name, p->num_tickets, cpu_time_ms,
      share_tenths / 10, share_tenths % 10);
  }
}

void check_usage_and_halt_after_time_s(int time_s) {
  uint64 ten_seconds_ticks = time_s * timer_get_freq();
  if (get_cur_num_ticks() - stats_start >= ten_seconds_ticks) {
    print_cpu_usage_table();
    halt();
  }
}