#ifndef _U_SYSCALLS_H
#define _U_SYSCALLS_H

#include "u_types.h"

#define STDIN 0
#define STDOUT 1

#define PROC_INFO_NAME_LEN 16
#define PROC_INFO_STATE_LEN 12

struct proc_info {
  int pid;
  int parent_pid;
  char name[PROC_INFO_NAME_LEN];
  char state[PROC_INFO_STATE_LEN];
};

int yield(void);

uint64 ticks(void);

int64 write(int fd, const void* buf, uint64 n);
int64 read(int fd, void* buf, uint64 n);
int64 peek(int fd);

int getpid(void);

int process_info(struct proc_info* buf, int max);

struct canvas* init_canvas(void);

int wait_for_vsync(void);

int spawn(const char* name, int stdin_fd, int stdout_fd);

[[noreturn]] void exit(int status);

int wait(int pid);

int pipe(int fds[2]);

int close(int fd);

#define SBRK_FAILED ((void*) -1)
void* sbrk(int increment);

int thread_create(void (*fn)(void*), void* arg);

[[noreturn]] void thread_exit(void);

// Wait until the thread with id `tid` has ended. Returns 0, or -1 if `tid`
// is not a thread this caller can join.
int thread_join(int tid);

// Where the model files of the inference engine are in this process.
struct model_info {
  const void* weights;
  uint64 weights_size;      // bytes
  const void* tokenizer;
  uint64 tokenizer_size;    // bytes
};

// Map the model image (see kernel/model.h) into this process, read-only, and
// fill in `info`. Returns 0, or -1 if no valid image was loaded at boot.
int model_map(struct model_info* info);

// A console descriptor of the caller's own, whatever its
// descriptors 0 and 1 are. Returns the descriptor, or -1.
int open_console(void);

#endif // _U_SYSCALLS_H