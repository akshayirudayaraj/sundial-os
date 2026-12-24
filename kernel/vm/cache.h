#ifndef _CACHE_H
#define _CACHE_H

#include "types.h"
#include "vm/mmu_map.h"

static inline uint64 data_line_size(void) {
  uint64 ctr;
  __asm__ volatile("mrs %0, CTR_EL0" : "=r"(ctr));
  return 4ULL << ((ctr >> 16) & 0b1111);
}

void clean_dcache_to_poc(const volatile void* va, uint64 size);

void invalidate_dcache(const volatile void* va, uint64 size);

void sync_dcache_icache(const volatile void* va, uint64 size);

#endif // _CACHE_H