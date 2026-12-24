#ifndef _RINGBUF_H
#define _RINGBUF_H

#include "types.h"

// Capacity of a ring buffer, in bytes.
#define RINGBUF_CAPACITY 512

// Fixed-size FIFO of bytes. When the buffer is full, a push drops the new
// byte and counts it; it never overwrites data that is not yet popped.
//
// The buffer does no locking. If an interrupt handler pushes and a process
// pops, the caller must disable interrupts around the pop.
typedef struct {
  uint8 data[RINGBUF_CAPACITY];
  size_t head;     // index of the next byte to pop
  size_t tail;     // index of the next free slot to push into
  size_t count;    // number of bytes now in the buffer
  size_t dropped;  // number of bytes dropped because the buffer was full
} ringbuf_t;

void ringbuf_init(ringbuf_t* rb);

// Adds byte to the buffer. Returns false (and counts a drop) if it is full.
bool ringbuf_push(ringbuf_t* rb, uint8 byte);

// Removes the oldest byte into *out. Returns false if the buffer is empty.
bool ringbuf_pop(ringbuf_t* rb, uint8* out);

bool ringbuf_is_empty(const ringbuf_t* rb);
bool ringbuf_is_full(const ringbuf_t* rb);

// Prints the indices, counts and bytes (oldest first) without removing them.
void ringbuf_print(const ringbuf_t* rb);

#endif  // _RINGBUF_H
