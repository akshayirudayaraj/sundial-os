#ifndef INIT_H
#define INIT_H

#include "file.h"
#include "userprogs.h"

// TODO: replace with small table
#define DEFAULT_TICKETS_SCHEDULER 100

struct proc* create_proc(struct proginfo* program, int parent_pid, file_t* fd0, file_t* fd1);

struct proc* create_thread_as_proc(void* fn, void* arg);

void init_processes(void);

#endif 