#include "mmu_map.h"
#include <stdint.h>

#include "utils.h"
#include "kalloc.h"
#include "mmu_macros.h"
#include "vm/mmu_regs.h"
#include "vm/tlb.h"

static bool pt_entry_not_table_or_page_entry(pt_entry_t pt_entry);
static int pt_set_next_pt(pagetable_t pagetable, uint64 index, pagetable_t* next_pagetable);
static int pt_set_next_pt_or_alloc(pagetable_t pagetable, uint64 index, pagetable_t* next_pagetable, 
  pt_entry_t* next_pt_entry, bool* used_kalloc);

pagetable_t pt_create(void) {
  return kalloc();
}

int pt_map_va_to_pa(pagetable_t pagetable, virt_addr_t va, phys_addr_t page_pa, uint64 attr) {
  if (!PAGE_ALIGNED(va) || !PAGE_ALIGNED(page_pa)) return -1;

  if (!top_bits_zero(va)) return -1;

  uint64 l0_index = pt_get_index(va, 0);
  uint64 l1_index = pt_get_index(va, 1);
  uint64 l2_index = pt_get_index(va, 2);
  uint64 l3_index = pt_get_index(va, 3);

  pt_entry_t l0_pt_entry, l1_pt_entry, l2_pt_entry;
  pagetable_t l1_pt, l2_pt, l3_pt;
  bool used_kalloc_l1_pt = false, used_kalloc_l2_pt = false, used_kalloc_l3_pt = false;

  if (pt_set_next_pt_or_alloc(pagetable, l0_index, &l1_pt, &l0_pt_entry, &used_kalloc_l1_pt) < 0) {
    if (used_kalloc_l1_pt) kfree(l1_pt);
    return -1;
  }

  if (pt_set_next_pt_or_alloc(l1_pt, l1_index, &l2_pt, &l1_pt_entry, &used_kalloc_l2_pt) < 0) {
    if (used_kalloc_l1_pt) kfree(l1_pt);
    if (used_kalloc_l2_pt) kfree(l2_pt);
    return -1;
  }

  if (pt_set_next_pt_or_alloc(l2_pt, l2_index, &l3_pt, &l2_pt_entry, &used_kalloc_l3_pt) < 0) {
    if (used_kalloc_l1_pt) kfree(l1_pt);
    if (used_kalloc_l2_pt) kfree(l2_pt);
    if (used_kalloc_l3_pt) kfree(l3_pt);
    return -1;
  }

  if (!pt_entry_not_table_or_page_entry(l3_pt[l3_index])) {
    if (used_kalloc_l1_pt) kfree(l1_pt);
    if (used_kalloc_l2_pt) kfree(l2_pt);
    if (used_kalloc_l3_pt) kfree(l3_pt);
    return -1; // already mapped
  }

  l3_pt[l3_index] = DESC_VALID | DESC_TABLE | page_pa | attr;

  // it's a ghost walk first, so here we actually make the edits to the pt if no errors
  pagetable[l0_index] = l0_pt_entry;
  l1_pt[l1_index] = l1_pt_entry;
  l2_pt[l2_index] = l2_pt_entry;

  return 0;
}

int pt_map_va_range_to_pa_range(pagetable_t pagetable, virt_addr_t va, phys_addr_t page_pa, uint64 attr, uint64 range_size_bytes) {
  if (!PAGE_ALIGNED(va) || !PAGE_ALIGNED(page_pa)) return -1;

  if (!top_bits_zero(va)) return -1;

  if (range_size_bytes % PAGE_SIZE != 0) return -1;

  for (uint64 i = 0; i < range_size_bytes / PAGE_SIZE; i++) {
    int success = pt_map_va_to_pa(pagetable, 
      (virt_addr_t) ((unsigned char*) va + i * PAGE_SIZE), 
      (virt_addr_t) ((unsigned char*) page_pa + i * PAGE_SIZE), 
      attr);

    if (success < 0) {
      return -1;
    }
  }

  return 0;
}

pt_entry_t* pt_get_last_level_entry(pagetable_t pagetable, virt_addr_t va) {
  if (!top_bits_zero(va)) return nullptr;

  uint64 l0_index = pt_get_index(va, 0);
  uint64 l1_index = pt_get_index(va, 1);
  uint64 l2_index = pt_get_index(va, 2);
  uint64 l3_index = pt_get_index(va, 3);

  pagetable_t l1_pt;
  if (pt_set_next_pt(pagetable, l0_index, &l1_pt) < 0) {
    return nullptr;
  }

  pagetable_t l2_pt;
  if (pt_set_next_pt(l1_pt, l1_index, &l2_pt) < 0) {
    return nullptr;
  }

  pagetable_t l3_pt;
  if (pt_set_next_pt(l2_pt, l2_index, &l3_pt) < 0) {
    return nullptr;
  }

  pt_entry_t* last_level_descriptor = &l3_pt[l3_index];
  if (pt_entry_not_table_or_page_entry(*last_level_descriptor)) return nullptr;

  return last_level_descriptor;
}

int pt_translate_va(pagetable_t pagetable, virt_addr_t va, phys_addr_t* pa) {
  if (!top_bits_zero(va)) return -1;

  uint64 l0_index = pt_get_index(va, 0);
  uint64 l1_index = pt_get_index(va, 1);
  uint64 l2_index = pt_get_index(va, 2);
  uint64 l3_index = pt_get_index(va, 3);
  uint64 page_offset = va & PAGE_MASK;

  pagetable_t l1_pt;
  if (pt_set_next_pt(pagetable, l0_index, &l1_pt) < 0) {
    return -1;
  }

  pagetable_t l2_pt;
  if (pt_set_next_pt(l1_pt, l1_index, &l2_pt) < 0) {
    return -1;
  }

  pagetable_t l3_pt;
  if (pt_set_next_pt(l2_pt, l2_index, &l3_pt) < 0) {
    return -1;
  }

  pt_entry_t last_level_descriptor = l3_pt[l3_index];
  if (pt_entry_not_table_or_page_entry(last_level_descriptor)) return -1;
  phys_addr_t phys_page_addr = last_level_descriptor & DESC_ADDR_MASK;

  *pa = phys_page_addr | page_offset;

  return 0;
}

int copy_to_address_space(pagetable_t pagetable, virt_addr_t va, const void* src, uint64 n) {
  while (n > 0) {
    phys_addr_t target_phys_addr_to_copy_into;
    int res = pt_translate_va(pagetable, va, &target_phys_addr_to_copy_into);
    if (res < 0) {
      return res;
    }

    uint64 remaining_bytes_in_page = PAGE_SIZE - (target_phys_addr_to_copy_into % PAGE_SIZE);
    uint64 bytes_to_copy = (n > remaining_bytes_in_page) ? remaining_bytes_in_page : n;

    virt_addr_t* corresponding_ptr_in_cur_vspace = mmu_pa_to_ptr(target_phys_addr_to_copy_into);
    memcpy(corresponding_ptr_in_cur_vspace, src, bytes_to_copy);

    src += bytes_to_copy;
    va += bytes_to_copy;
    n -= bytes_to_copy;
  }

  return 0;
}

void pagetable_destroy(pagetable_t pagetable) {
  if (pagetable == nullptr) return;

  uint64 first_kernel_l0_index = pt_get_index(KERNEL_VIRTUAL_BASE, 0);

  for (uint64 l0_index = 0; l0_index < TABLE_ENTRIES; l0_index++) {
    pagetable_t l1_pt;
    if (pt_set_next_pt(pagetable, l0_index, &l1_pt) < 0) continue;

    bool lower_half = l0_index < first_kernel_l0_index;

    for (uint64 l1_index = 0; l1_index < TABLE_ENTRIES; l1_index++) {
      pagetable_t l2_pt;
      if (pt_set_next_pt(l1_pt, l1_index, &l2_pt) < 0) continue;

      for (uint64 l2_index = 0; l2_index < TABLE_ENTRIES; l2_index++) {
        pagetable_t l3_pt;
        if (pt_set_next_pt(l2_pt, l2_index, &l3_pt) < 0) continue;

        // only the lower half owns the pages it maps (and canvases aren't from kalloc)
        for (uint64 l3_index = 0; lower_half && l3_index < TABLE_ENTRIES; l3_index++) {
          pt_entry_t l3_pt_entry = l3_pt[l3_index];
          if (pt_entry_not_table_or_page_entry(l3_pt_entry)) continue;

          phys_addr_t page_pa = l3_pt_entry & DESC_ADDR_MASK;
          if (is_kalloc_page(page_pa)) kfree(mmu_pa_to_ptr(page_pa));
        }

        kfree(l3_pt);
      }

      kfree(l2_pt);
    }

    kfree(l1_pt);
  }

  kfree(pagetable);
}

static bool pt_entry_not_table_or_page_entry(pt_entry_t pt_entry) {
  return (pt_entry & DESC_TABLE_ATTR) != 0b11;
}

static int pt_set_next_pt(pagetable_t pagetable, uint64 index, pagetable_t* next_pagetable) {
  pt_entry_t pt_entry = pagetable[index];
  if (pt_entry_not_table_or_page_entry(pt_entry)) return -1;

  *next_pagetable = mmu_pa_to_ptr(pagetable[index] & DESC_ADDR_MASK);
  return 0;
}

static int pt_set_next_pt_or_alloc(pagetable_t pagetable, uint64 index, pagetable_t* next_pagetable, 
  pt_entry_t* next_pt_entry, bool* used_kalloc) {

  pt_entry_t pt_entry = pagetable[index];
  if (pt_entry_not_table_or_page_entry(pt_entry)) {
    pagetable_t new_pt = pt_create();
    if (!new_pt) return -1;
    
    *used_kalloc = true;
    phys_addr_t pa = mmu_ptr_to_pa(new_pt);
    pt_entry = DESC_VALID | DESC_TABLE | pa;
  }

  *next_pagetable = mmu_pa_to_ptr(pt_entry & DESC_ADDR_MASK);
  *next_pt_entry = pt_entry;

  return 0;
}

int pt_map_va_range_to_fresh_pa_range(pagetable_t root_pagetable, virt_addr_t va, uint64 attr, uint64 range_size_bytes) {
  if (!PAGE_ALIGNED(va)) return -1;

  if (!top_bits_zero(va)) return -1;

  virt_addr_t start = va;
  virt_addr_t end = PAGE_ALIGN_UP(va + range_size_bytes);
  uint64 num_pages_to_map = (end - start) / PAGE_SIZE;

  for (uint64 i = 0; i < num_pages_to_map; i++) {
    virt_addr_t* page = kalloc();
    if (page == nullptr) {
      pt_unmap_va_range_from_pa(root_pagetable, start, i * PAGE_SIZE);
      return -1;
    }

    int res = pt_map_va_to_pa(root_pagetable, start + i * PAGE_SIZE, 
      mmu_ptr_to_pa(page), attr);

    if (res < 0) {
      kfree(page);
      pt_unmap_va_range_from_pa(root_pagetable, start, i * PAGE_SIZE);
      return res;
    }
  }

  return 0;
}

int pt_unmap_va_from_pa(pagetable_t root_pagetable, virt_addr_t va) {
  if (!PAGE_ALIGNED(va)) return -1;

  pt_entry_t* last_level_descriptor = pt_get_last_level_entry(root_pagetable, va);
  if (last_level_descriptor == nullptr) return -1;

  phys_addr_t page = *last_level_descriptor & DESC_ADDR_MASK;
  
  *last_level_descriptor = 0;
  tlb_flush_va(va);

  if (is_kalloc_page(page)) {
    kfree(mmu_pa_to_ptr(page));
  }

  return 0;
}

int pt_unmap_va_range_from_pa(pagetable_t root_pagetable, virt_addr_t va, uint64 range_size_bytes) {
  if (!PAGE_ALIGNED(va)) return -1;

  if (range_size_bytes % PAGE_SIZE != 0) return -1;

  for (uint64 i = 0; (i * PAGE_SIZE) < range_size_bytes; i++) {
    if (pt_unmap_va_from_pa(root_pagetable, va + i * PAGE_SIZE) < 0) {
      return -1;
    }
  }

  return 0;
}