#ifndef _SYSCALL_H
#define _SYSCALL_H

#include "proc.h"
#include "types.h"

#define SYS_yield 0
#define SYS_ticks 1
#define SYS_write 2
#define SYS_read 3
#define SYS_peek 4
#define SYS_getpid 5
#define SYS_process_info 6
#define SYS_init_canvas 7
#define SYS_wait_for_vsync 8
#define SYS_spawn 9
#define SYS_exit 10
#define SYS_wait 11
#define SYS_pipe 12
#define SYS_close 13
#define SYS_sbrk 14
#define SYS_thread_create 15
#define SYS_thread_exit 16
#define SYS_thread_join 17
#define SYS_model_map 18
#define SYS_open_console 51

[[noreturn]] void handle_syscall(context_t* ctx, uint64 number);

#define NUM_WINDOW_CELLS 4

void free_window_cell(struct proc* p);

int64 sys_yield(context_t* ctx);
int64 sys_ticks(context_t* ctx);
int64 sys_write(context_t* ctx);
int64 sys_read(context_t* ctx);
int64 sys_peek(context_t* ctx);
int64 sys_getpid(context_t* ctx);
int64 sys_process_info(context_t* ctx);
int64 sys_init_canvas(context_t* ctx);
int64 sys_wait_for_vsync(context_t* ctx);
int64 sys_spawn(context_t* ctx);
int64 sys_exit(context_t* ctx);
int64 sys_wait(context_t* ctx);
int64 sys_pipe(context_t* ctx);
int64 sys_close(context_t* ctx);
int64 sys_sbrk(context_t* ctx);
int64 sys_thread_create(context_t* ctx);
int64 sys_thread_exit(context_t* ctx);
int64 sys_thread_join(context_t* ctx);
int64 sys_model_map(context_t* ctx);
int64 sys_open_console(context_t* ctx);

#endif // _SYSCALL_H