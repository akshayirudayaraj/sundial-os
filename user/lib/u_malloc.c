#include "u_malloc.h"
#include <stdint.h>

#include "u_types.h"
#include "u_syscalls.h"

static uintptr_t heap_start;
static uintptr_t heap_break;

static bool lock;

static uint64 round_up_to_min_block_size(uint64 x) {
  if (x % MIN_BLOCK_SIZE_BYTES == 0) {
    return x;
  } else {
    return ((x / MIN_BLOCK_SIZE_BYTES) + 1) * MIN_BLOCK_SIZE_BYTES;
  }
}

// TODO: make guard lock-like wrapper / abstract

void* malloc(uint64 request_bytes) {
  while (__atomic_test_and_set(&lock, __ATOMIC_SEQ_CST) != 0) {
    yield();
  }

  if (request_bytes == 0) {
    __atomic_clear(&lock, __ATOMIC_SEQ_CST);
    return nullptr;
  }

  if (heap_start == 0 || heap_break == 0) {
    void* res = sbrk(0);
    if (res == SBRK_FAILED) {
      __atomic_clear(&lock, __ATOMIC_SEQ_CST);
      return nullptr;
    }

    heap_start = (uintptr_t) res;
    heap_break = (uintptr_t) res;
  }

  uint64 aligned_request_bytes = round_up_to_min_block_size(request_bytes);

  void* scan_ptr = (void*) heap_start;
  while ((uintptr_t) scan_ptr < heap_break) { // must start with a header if they're unequal
    header_t* seg_header = (header_t*) scan_ptr;
    if (seg_header->free) {
      uint64 bytes_to_offer = seg_header->segment_len_bytes;

      // merge later segs
      header_t* later_seg_to_check = (header_t*) ((void*) seg_header + sizeof(header_t) + seg_header->segment_len_bytes);
      while ( ((uintptr_t) later_seg_to_check < heap_break) && later_seg_to_check->free) {
        uint64 byte_increment = sizeof(header_t) + later_seg_to_check->segment_len_bytes;
        later_seg_to_check = (header_t*) ((void*) later_seg_to_check + byte_increment);
        bytes_to_offer += byte_increment;
      }

      seg_header->segment_len_bytes = bytes_to_offer;

      if (aligned_request_bytes <= seg_header->segment_len_bytes) {
        seg_header->free = false;
        
        // if space, set up free block at the end of block being given
        if ((sizeof(header_t) + MIN_BLOCK_SIZE_BYTES) <= (seg_header->segment_len_bytes - aligned_request_bytes)) {
          header_t* next_seg_header = (header_t*) ((void*) seg_header + sizeof(header_t) + aligned_request_bytes);
          next_seg_header->free = true;
          next_seg_header->segment_len_bytes = seg_header->segment_len_bytes - aligned_request_bytes - sizeof(header_t);
  
          seg_header->segment_len_bytes = aligned_request_bytes;
        }
        
        __atomic_clear(&lock, __ATOMIC_SEQ_CST);
        return ((void*) (seg_header) + sizeof(header_t));
      }
    }

    scan_ptr += sizeof(header_t) +  seg_header->segment_len_bytes;
  }

  void* res = sbrk(sizeof(header_t) + aligned_request_bytes);
  if (res == SBRK_FAILED) {
    __atomic_clear(&lock, __ATOMIC_SEQ_CST);
    return nullptr;
  }

  header_t* seg_header = (header_t*) scan_ptr;
  seg_header->free = false;
  seg_header->segment_len_bytes = aligned_request_bytes;

  heap_break += sizeof(header_t) + aligned_request_bytes;

  __atomic_clear(&lock, __ATOMIC_SEQ_CST);
  return ((void*) (seg_header) + sizeof(header_t));
}

int free(void* ptr) {
  while (__atomic_test_and_set(&lock, __ATOMIC_SEQ_CST) != 0) {
    yield();
  }

  if (ptr == nullptr) {
    __atomic_clear(&lock, __ATOMIC_SEQ_CST);
    return -1;
  }

  if ((uintptr_t) ptr % MIN_BLOCK_SIZE_BYTES != 0) {
    __atomic_clear(&lock, __ATOMIC_SEQ_CST);
    return -1;
  }

  header_t* seg_header = (header_t*) ((void*) ptr - sizeof(header_t));
  seg_header->free = true;

  __atomic_clear(&lock, __ATOMIC_SEQ_CST);
  return 0;
}