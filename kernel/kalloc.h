#ifndef _KALLOC_H
#define _KALLOC_H

#include "memlayout.h"
#include "types.h"
#include "vm/mmu_macros.h"

// Number of pages in the kernel page pool
#define NPAGES ((KALLOC_LIMIT - KALLOC_BASE) >> PAGE_SHIFT)

// Allocates one zeroed page from the kernel page pool.
// Returns the page as a pointer (see mmu_pa_to_ptr in vm/mmu_macros.h), or
// nullptr if no page is free.
void* kalloc(void);

// Returns a page from kalloc to the pool. ptr is in the same form kalloc returns.
void kfree(void* ptr);

// Returns the number of free pages in the pool.
uint64 kalloc_nfree(void);

// Returns true if the physical address pa lies in the kernel page pool.
// Kernel mappings and devices lie outside the pool.
bool is_kalloc_page(uint64 pa);

#endif  // _KALLOC_H