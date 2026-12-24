#include "ringbuf.h"
#include "printf.h"

void ringbuf_init(ringbuf_t* rb) {
  rb->head = 0;
  rb->tail = 0;
  rb->count = 0;
  rb->dropped = 0;
}

bool ringbuf_push(ringbuf_t* rb, uint8 byte) {
  if (ringbuf_is_full(rb)) {
    rb->dropped++;
    return false;
  }
  rb->data[rb->tail] = byte;
  rb->tail = (rb->tail + 1) % RINGBUF_CAPACITY;
  rb->count++;
  return true;
}

bool ringbuf_pop(ringbuf_t* rb, uint8* out) {
  if (ringbuf_is_empty(rb)) {
    return false;
  }
  *out = rb->data[rb->head];
  rb->head = (rb->head + 1) % RINGBUF_CAPACITY;
  rb->count--;
  return true;
}

bool ringbuf_is_empty(const ringbuf_t* rb) {
  return rb->count == 0;
}

bool ringbuf_is_full(const ringbuf_t* rb) {
  return rb->count == RINGBUF_CAPACITY;
}

void ringbuf_print(const ringbuf_t* rb) {
  printf("ringbuf: count=%lu/%d head=%lu tail=%lu dropped=%lu [",
         rb->count, RINGBUF_CAPACITY, rb->head, rb->tail, rb->dropped);
  for (size_t i = 0; i < rb->count; i++) {
    uint8 b = rb->data[(rb->head + i) % RINGBUF_CAPACITY];
    if (b >= 0x20 && b < 0x7f) {
      printf("%c", b);
    } else {
      printf("\\x%02x", b);
    }
  }
  printf("]\r\n");
}
