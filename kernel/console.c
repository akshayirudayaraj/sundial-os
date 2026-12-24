#include "console.h"

#include "ringbuf.h"
#include "interrupts.h"
#include "scheduling.h"
#include "proc.h"
#include "compositor.h"
#include "printf.h"

int foreground_pid = -1;

enum EscapeState {
  NORMAL,
  ESC_STAGE_1, // "ESC" pressed
  ESC_STAGE_2 // "ESC [" pressed
};

static enum EscapeState escape_state;

void console_handle_input(char c) {
  if (foreground_pid == -1) {
    return;
  }

  if (c == '\e') {
    reset_escape_state();
    escape_state = ESC_STAGE_1;
    return;
  } else if (c == '[' && escape_state == ESC_STAGE_1) {
    escape_state = ESC_STAGE_2;
    return;
  } else if (c == 'Z' && escape_state == ESC_STAGE_2) {
    next_foreground_pid();
    border_redraws_left = 2;
    printf("\nNow focusing on process: %s\r\n", proc_table[foreground_pid].shared_state->name);
    escape_state = NORMAL;
    return;
  }

  reset_escape_state();
  ringbuf_push(&(proc_table[foreground_pid].shared_state->input_buf), c);
  wakeup(&(proc_table[foreground_pid].shared_state->input_buf));
}

void next_foreground_pid() {
  for (int i = foreground_pid + 1, counter = 0; 
        counter < N_PROC - 1; // no revisit needed
        i++, counter++) {
    i %= N_PROC;
    if (proc_table[i].process_state != UNUSED 
        && proc_table[i].process_state != ZOMBIE
        && proc_table[i].shared_state->reads_keyboard) {
      foreground_pid = i;
      return;
    }
  }
  foreground_pid = -1;
}

void reset_escape_state() {
  if (escape_state == ESC_STAGE_1) {
    ringbuf_push(&(proc_table[foreground_pid].shared_state->input_buf), '\e');
  } else if (escape_state == ESC_STAGE_2) {
    ringbuf_push(&(proc_table[foreground_pid].shared_state->input_buf), '\e');
    ringbuf_push(&(proc_table[foreground_pid].shared_state->input_buf), '[');
  }

  escape_state = NORMAL;
}

char console_getc(void) {
  if (cur_proc->shared_state->reads_keyboard == false) {
    if (foreground_pid == -1 || ancestor_has_foreground_pid(cur_proc->pid)) {
      foreground_pid = cur_proc->shared_state->main_thread_pid;
    }
  }

  cur_proc->shared_state->reads_keyboard = true;
  if (foreground_pid == -1) {
    foreground_pid = cur_proc->shared_state->main_thread_pid;
  }

  unsigned long flags = disable_interrupts();

  while (ringbuf_is_empty(&(cur_proc->shared_state->input_buf))) {
    block(&(cur_proc->shared_state->input_buf)); // block on addr of buf
    flags = disable_interrupts();
  }

  unsigned char c;
  ringbuf_pop(&(cur_proc->shared_state->input_buf), &c);

  restore_interrupts(flags);

  return c;
}

int console_hasc(void) {
  if (cur_proc->shared_state->reads_keyboard == false) {
    if (foreground_pid == -1 || ancestor_has_foreground_pid(cur_proc->pid)) {
      foreground_pid = cur_proc->shared_state->main_thread_pid;
    }
  }

  cur_proc->shared_state->reads_keyboard = true;
  if (foreground_pid == -1) {
    foreground_pid = cur_proc->shared_state->main_thread_pid;
  }

  return (cur_proc->shared_state->input_buf).count;
}

bool ancestor_has_foreground_pid(int pid) {
  struct proc* p = &proc_table[pid];

  while (p->shared_state->parent_pid != -1) {
    if (p->shared_state->parent_pid == foreground_pid) return true;
    p = &proc_table[p->shared_state->parent_pid];
  }

  return false;
}