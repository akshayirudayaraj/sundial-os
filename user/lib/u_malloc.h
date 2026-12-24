#ifndef _U_MALLOC_H
#define _U_MALLOC_H

#include "u_types.h"

#define MIN_BLOCK_SIZE_BYTES 16

// segment len bytes does not include the header bytes
typedef struct header {
  _Alignas(16) uint64 segment_len_bytes;
  bool free;
} header_t;

void* malloc(uint64 bytes);

// puts the onus on the user to input a valid pointer!
int free(void* ptr);

#endif // _U_MALLOC_H