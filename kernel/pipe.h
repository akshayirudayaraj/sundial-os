#ifndef _PIPE_H
#define _PIPE_H

#include "ringbuf.h"
#include "file.h"

typedef struct pipe {
  ringbuf_t buf;
  file_t read_head;
  file_t write_head;
  char read_channel;
  char write_channel;
} pipe_t;

#define N_PIPES 32
extern pipe_t pipe_table[N_PIPES];

#endif // _PIPE_H