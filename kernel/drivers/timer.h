#ifndef _DRIVERS_TIMER_H
#define _DRIVERS_TIMER_H

#include "types.h"

// ARM generic timer (EL1 physical timer) on core 0 of the Raspberry Pi 3B.
// Accessed through system registers, not MMIO.

// Timer interrupts per second: the kernel's heartbeat. Other periods are
// counted in these ticks.
#define TIMER_HZ 600

// Ticks between screen refreshes: 600 / 10 = 60 Hz.
#define REFRESH_TICKS 10

// Ticks per scheduler quantum, i.e. how long a process runs before the timer
// preempts it: 6 / 600 s = 10 ms.
#define QUANTUM_TICKS 6

// Number of timer interrupts since the timer started.
extern volatile uint64 interrupt_counter;

// CNTP_CTL_EL0 bits
#define CNTP_CTL_ENABLE (0b1 << 0)   // timer enabled
#define CNTP_CTL_IMASK (0b1 << 1)    // 1 = interrupt masked
#define CNTP_CTL_ISTATUS (0b1 << 2)  // read-only: 1 = timer condition met

// Reads the tick rate, computes the period of one tick (1 / TIMER_HZ s),
// records `callback` (the scheduler), arms the first interrupt, and enables
// the timer.
void timer_init(void (*callback)(void) __attribute__((noreturn)));

// Arms the timer to fire `interval_ticks` ticks from now.
void timer_set(uint64 interval_ticks);

// Returns the current 64-bit tick count (CNTPCT_EL0).
uint64 get_cur_num_ticks(void);

// Return tick rate (ticks/s)
uint64 timer_get_freq(void);

// Milliseconds since the timer started, from interrupt_counter. Resolution is
// one timer period (1000 / TIMER_HZ ms).
uint64 get_time_ms(void);

// Called on every timer interrupt: counts the tick and re-arms the timer one
// period after the previous deadline. Every QUANTUM_TICKS-th tick it calls
// the callback (the scheduler), which does not return; on other ticks it
// returns and the caller resumes the interrupted process.
void timer_interrupt(void);

#endif  // _DRIVERS_TIMER_H
