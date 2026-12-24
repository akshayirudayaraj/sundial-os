#include "timer.h"
#include "utils.h"
#include "debug.h"
#include "compositor.h"
#include "aarch64.h"

// CNTP_TVAL_EL0 is a signed 32-bit down-counter, so larger intervals don't fit.
#define TIMER_MAX_INTERVAL 0x7fffffffUL

static void (*timer_callback)(void) __attribute__((noreturn));
static uint64 tick_rate;
static uint64 tick_period;  // counter ticks between timer interrupts (1 / TIMER_HZ s)
static uint64 next_deadline;  // absolute counter value of the next interrupt

static void timer_set_deadline(uint64 deadline) {
  __asm__ volatile("msr CNTP_CVAL_EL0, %0" : : "r"(deadline));
}

volatile uint64 interrupt_counter = 0;

void timer_init(void (*callback)(void) __attribute__((noreturn))) {
  CHECK(callback != nullptr);

  uint64 freq;
  __asm__ volatile("mrs %0, CNTFRQ_EL0" : "=r"(freq));
  freq &= 0xffffffff; // upper 32 bits are reserved
  CHECK(freq != 0);
  tick_rate = freq;

  // counter ticks per timer interrupt = (ticks / second) / (interrupts / second)
  tick_period = freq / TIMER_HZ;
  CHECK(tick_period != 0);

  timer_callback = callback;

  next_deadline = get_cur_num_ticks() + tick_period;
  timer_set_deadline(next_deadline);

  uint64 ctl = CNTP_CTL_ENABLE; // enabled, interrupt not masked
  __asm__ volatile("msr CNTP_CTL_EL0, %0" : : "r"(ctl));

  uint64 kctl = CNTKCTL_VALUE;
  __asm__ volatile("msr CNTKCTL_EL1, %0" : : "r"(kctl));
}

void timer_set(uint64 interval_ticks) {
  CHECK(interval_ticks != 0);
  CHECK(interval_ticks <= TIMER_MAX_INTERVAL);

  // writing TVAL also clears ISTATUS, acknowledging a pending interrupt
  __asm__ volatile("msr CNTP_TVAL_EL0, %0" : : "r"(interval_ticks));
}

uint64 timer_get_freq() {
  return tick_rate;
}

uint64 get_cur_num_ticks(void) {
  uint64 ticks;
  // isb so the read isn't done early, before the preceding instructions
  __asm__ volatile("isb; mrs %0, CNTPCT_EL0" : "=r"(ticks) : : "memory");
  return ticks;
}

uint64 get_time_ms(void) {
  return interrupt_counter * 1000 / TIMER_HZ;
}

void timer_interrupt(void) {
  interrupt_counter++;

  next_deadline += tick_period;
  uint64 now = get_cur_num_ticks();
  while (next_deadline <= now) {
    next_deadline += tick_period;
  }
  timer_set_deadline(next_deadline);

  if (interrupt_counter % REFRESH_TICKS == 0) {
    compositor_tick();
  }

  if (interrupt_counter % QUANTUM_TICKS == 0) {
    timer_callback();
  }
}
