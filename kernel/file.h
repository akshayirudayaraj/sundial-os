#ifndef _FILE_H
#define _FILE_H

#include "types.h"

enum Resource {
  FILE_CONSOLE,
  PIPE_READ_END,
  PIPE_WRITE_END,
};

typedef struct file {
  enum Resource resource_type;
  uint64 ref_count;
  union {
    struct pipe* pipe; // tagged union!
  };
} file_t;

extern file_t uart_console;

#endif // _FILE_H