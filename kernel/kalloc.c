#include "kalloc.h"

#include "memlayout.h"
#include "utils.h"  
#include "vm/mmu_macros.h"

// used[i] is true if the page at KALLOC_BASE + i * PAGE_SIZE is allocated.
static bool used[NPAGES];

// Where kalloc() starts looking for a free page: just after the page that it
// handed out last, so that it does not scan past all the pages in use every
// time. The search wraps around at the end of the pool.
static uint64 next;

void* kalloc(void) {
  for (uint64 n = 0; n < NPAGES; n++) {
    uint64 i = (next + n) % NPAGES;
    if (!used[i]) {
      used[i] = true;
      next = (i + 1) % NPAGES;
      void* page = mmu_pa_to_ptr(KALLOC_BASE + (i << PAGE_SHIFT));
      memset(page, 0, PAGE_SIZE);
      return page;
    }
  }
  return nullptr;
}

void kfree(void* ptr) {
  uint64 pa = mmu_ptr_to_pa(ptr);
  if (!is_kalloc_page(pa) || !PAGE_ALIGNED(pa)) {
    panic("kfree: %p is not a kalloc page", ptr);
  }
  uint64 i = (pa - KALLOC_BASE) >> PAGE_SHIFT;
  if (!used[i]) {
    panic("kfree: page %p is already free", ptr);
  }
  used[i] = false;
}

uint64 kalloc_nfree(void) {
  uint64 n = 0;
  for (uint64 i = 0; i < NPAGES; i++) {
    if (!used[i]) {
      n++;
    }
  }
  return n;
}

bool is_kalloc_page(uint64 pa) {
  return pa >= KALLOC_BASE && pa < KALLOC_LIMIT;
}