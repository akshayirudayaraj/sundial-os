#include "drivers/uart.h"
#include "drivers/timer.h"
#include "drivers/fb.h"

#include "printf.h"
#include "init.h"
#include "proc.h"
#include "context.h"
#include "exceptions.h"
#include "interrupts.h"
#include "scheduling.h"
#include "console.h"
#include "compositor.h"
#include "utils.h"
#include "vm/mmu_init.h"
#include "vm/mmu_macros.h"
#include "vm/mmu_switch.h"
#include "vm/mmu_test.h"

uint64 stats_start;

void kernel_main(void) {
  uart_init();

  exception_init(exception_vector_table);

  printf("Hello world from Sundial OS!\r\n");

  mmu_run_tests();

  fb_init();

  mmu_init();

  timer_init(yield);

  init_processes();
  
  enable_interrupt_controller();

  stats_start = get_cur_num_ticks();

  int HELLO_PROC_TABLE_IDX = 0;
  cur_proc = &proc_table[HELLO_PROC_TABLE_IDX];
  cur_proc->process_state = RUNNING;
  cur_proc->run_start = get_cur_num_ticks();

  mmu_switch_pagetable(mmu_ptr_to_pa(cur_proc->shared_state->top_level_pt));

  restore_context(cur_proc->saved_ctx);
}