#include "cache.h"

void clean_dcache_to_poc(const volatile void* va, uint64 size) {
  uint64 line_sz = data_line_size();
  for (uint64 a = (uint64)va & ~(line_sz - 1); // round down to start of cache line
      a < (uint64)va + size; a += line_sz) {
    __asm__ volatile("dc cvac, %0" : : "r"(a) : "memory");
  }
  __asm__ volatile("dsb sy" : : : "memory");
}

void invalidate_dcache(const volatile void* va, uint64 size) {
  __asm__ volatile("dsb sy" : : : "memory");
  uint64 line_sz = data_line_size();
  for (uint64 a = (uint64)va & ~(line_sz - 1); // round down to start of cache line
      a < (uint64)va + size; a += line_sz) {
    __asm__ volatile("dc ivac, %0" : : "r"(a) : "memory");
  }
  __asm__ volatile("dsb sy" : : : "memory");
}

void sync_dcache_icache(const volatile void* va, uint64 size) {
  uint64 line_sz = data_line_size();
  for (uint64 a = (uint64)va & ~(line_sz - 1); // round down to start of cache line
      a < (uint64)va + size; a += line_sz) {
    __asm__ volatile("dc cvau, %0" : : "r"(a) : "memory");
  }

  __asm__ volatile("dsb ish" : : : "memory");

  __asm__ volatile("ic iallu" : : : "memory");

  __asm__ volatile("dsb ish" : : : "memory");
  __asm__ volatile("isb" : : : "memory");
}