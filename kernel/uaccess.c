#include <stdint.h>
#include "limits.h"
#include "memlayout.h"
#include "proc.h"
#include "types.h"
#include "stdbool.h"
#include "uaccess.h"
#include "utils.h"
#include "vm/mmu_macros.h"
#include "vm/mmu_map.h"
#include "vm/mmu_regs.h"

// AP[1] (bit 6): EL0 can access. AP[2] (bit 7): read-only.
#define DESC_AP_EL0_ACCESS (U64C(1) << 6)
#define DESC_AP_READ_ONLY (U64C(1) << 7)

static bool user_page_ok(uintptr_t va, bool writable) {
  pt_entry_t* pt_entry = pt_get_last_level_entry(cur_proc->shared_state->top_level_pt, va);
  if (pt_entry == nullptr) return false;

  if (!(*pt_entry & DESC_AP_EL0_ACCESS)) return false;
  if (writable && (*pt_entry & DESC_AP_READ_ONLY)) return false;

  return true;
}

bool user_range_ok(const void* uaddr, uint64 n, bool writable) {
  uintptr_t start = (uintptr_t) uaddr;
  uintptr_t end = start + n;

  if (n == 0) return true;
  if (end < start) return false; // overflow check
  if (start < USER_MIN_VA || end > KERNEL_VIRTUAL_BASE) return false;

  for (uintptr_t page = PAGE_ALIGN_DOWN(start); page < end; page += PAGE_SIZE) {
    if (!user_page_ok(page, writable)) return false;
  }

  return true;
}

int copy_from_user(void* kdst, const void* usrc, uint64 n) {
  if (!user_range_ok(usrc, n, false)) {
    return -1;
  }

  memcpy(kdst, usrc, n);

  return 0;
}

int copy_to_user(void* udst, const void* ksrc, uint64 n) {
  if (!user_range_ok(udst, n, true)) {
    return -1;
  }

  memcpy(udst, ksrc, n);

  return 0;
}