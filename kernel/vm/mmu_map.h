#ifndef _MMU_MAP_H
#define _MMU_MAP_H

#include "types.h"

// A page table (at any level): a pointer to its 512 descriptors.
typedef uint64 pt_entry_t;
typedef uintptr_t virt_addr_t;
typedef uintptr_t phys_addr_t;
typedef pt_entry_t* pagetable_t;

// Add more typedefs here, if you find them useful (for example, for virtual
// and physical addresses).

// Declare your page table functions here. Write a comment for each one that
// says what it does, what its arguments mean, what it returns, and in which
// cases it fails. Your API needs functions that:
//
// create a page table;
// allocate one zeroed page with kalloc() and return nullptr if no page is free.
pagetable_t pt_create(void);

// map one virtual page to one physical page, allocating any missing tables
// on the way down, and rejecting duplicate and invalid mappings (unaligned pa/va, va with bits 63:48 set);
// returns success or failure (-1)
int pt_map_va_to_pa(pagetable_t root_pagetable, virt_addr_t va, phys_addr_t page_pa, uint64 attr);

// map a contiguous range of virtual pages to contiguous physical pages;
// same failure conditions as `pt_map_va_to_pa`. returns success/failure.
// partial mappings can occur (e.g., if failure somewhere in the middle of mapping a range), but any given va to pa
// page mapping is guaranteed to be complete.
int pt_map_va_range_to_pa_range(pagetable_t root_pagetable, virt_addr_t va, phys_addr_t page_pa,
   uint64 attr, uint64 range_size_bytes);

// walk a page table to find the last-level descriptor for a virtual address; and
// returns nullptr if addr not mapped
pt_entry_t* pt_get_last_level_entry(pagetable_t root_pagetable, virt_addr_t va);

// translate a virtual address into a physical address.
// this interface is chosen to be able to return success (0) or failure (-1) if va isn't mapped.
int pt_translate_va(pagetable_t root_pagetable, virt_addr_t va, phys_addr_t* pa);

// Copies n bytes from kernel memory at src to virtual address va in the
// address space of the page table `pagetable`, which does not have to be active.
//
// returns: 0 on success, or -1 if a page of [va, va + n) is not mapped in
// pagetable (in which case the bytes before that page may have been copied).
int copy_to_address_space(pagetable_t pagetable, virt_addr_t va, const void* src, uint64 n);

void pagetable_destroy(pagetable_t pagetable);

// physical pages need not be allocated yet.
// no partial mappings - all or nothing and will return -1 on a failure.
int pt_map_va_range_to_fresh_pa_range(pagetable_t root_pagetable, virt_addr_t va, uint64 attr, uint64 range_size_bytes);

// unmaps pa from va. requires page-aligned va.
// rejects invalid mappings.
int pt_unmap_va_from_pa(pagetable_t root_pagetable, virt_addr_t va);

// failure is not all or nothing. an unmapped page in the range is an error.
// range must be a multiple of page size.
int pt_unmap_va_range_from_pa(pagetable_t root_pagetable, virt_addr_t va, uint64 range_size_bytes);

#endif  // _MMU_MAP_H