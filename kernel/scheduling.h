#ifndef _SCHEDULING_H
#define _SCHEDULING_H

#include "proc.h"

[[noreturn]] void handle_yield(context_t* context);

[[noreturn]] void yield();

[[noreturn]] void scheduler();

[[noreturn]] void resume(struct proc* p);

struct proc* pick_next_round_robin();
struct proc* pick_next_stride();

void print_cpu_usage_table(void);
void check_usage_and_halt_after_time_s(int time_s);
[[noreturn]] void halt(void);

void block(void* chan);
void wakeup(void* chan);

#endif // _SCHEDULING_H
