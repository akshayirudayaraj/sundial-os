#include "vm/mmu_test.h"

#include "kalloc.h"
#include "printf.h"
#include "vm/mmu_macros.h"
#include "vm/mmu_map.h"
#include "vm/mmu_regs.h"
#include "vm/mmu_test_synth.h"

#define EXPECT(EXPR)                                              \
  do {                                                            \
    if (!(EXPR)) {                                                \
      printf("  line %d: expected %s\r\n", __LINE__, #EXPR);      \
      return false;                                               \
    }                                                             \
  } while (0)

struct map_case {
  virt_addr_t va;
  phys_addr_t pa;
  uint64 attr;
};

// indices are [l0, l1, l2, l3]
static const struct map_case map_cases[] = {
  {0x400000, 0x0A000000, DESC_DATA_PAGE_ATTR},        // [0, 0, 2, 0]
  {0x401000, 0x0B000000, DESC_CODE_PAGE_ATTR},        // [0, 0, 2, 1]
  {0x600000, 0x0C000000, DESC_KERN_PAGE_ATTR},        // [0, 0, 3, 0]
  {0x40000000, 0x3F200000, DESC_DEV_PAGE_ATTR},       // [0, 1, 0, 0]
  {0x8000000000, 0x0D000000, DESC_RWX_PAGE_ATTR},     // [1, 0, 0, 0]
  {0xFFFFFFFFF000, 0x0E000000, DESC_DATA_PAGE_ATTR},  // [511, 511, 511, 511]
};

#define NUM_MAP_CASES (sizeof(map_cases) / sizeof(map_cases[0]))
// 3 + 0 + 1 + 2 + 3 + 3 tables below the top-level table
#define NUM_MAP_CASE_TABLES 12

static const virt_addr_t unmapped_vas[] = {
  0x402000,                // [0, 0, 2, 2]: empty last-level descriptor
  0x800000,                // [0, 0, 4, 0]: no last-level table
  0x80000000,              // [0, 2, 0, 0]: no 3rd-level table
  0x10000000000,           // [2, 0, 0, 0]: no 2nd-level table
  (1UL << 48) | 0x400000,  // bit 48 set
};

#define NUM_UNMAPPED_VAS (sizeof(unmapped_vas) / sizeof(unmapped_vas[0]))

static bool is_mapped(pagetable_t pt, virt_addr_t va);
static bool translates_to(pagetable_t pt, virt_addr_t va, phys_addr_t expected_pa);
static pagetable_t create_pt_with_map_cases(void);
static bool test_map(void);
static bool test_walk_and_translate(void);
static bool test_reject_invalid(void);
static bool test_no_leak_on_failed_alloc(void);
static bool test_map_range(void);
static bool test_synth_pt(void);
static void run_test(const char* name, bool (*test)(void), int* num_failed);

void mmu_run_tests(void) {
  int num_failed = 0;

  run_test("map pages", test_map, &num_failed);
  run_test("walk and translate", test_walk_and_translate, &num_failed);
  run_test("reject duplicate and invalid mappings", test_reject_invalid, &num_failed);
  run_test("no leak on failed table alloc", test_no_leak_on_failed_alloc, &num_failed);
  run_test("map range", test_map_range, &num_failed);
  run_test("synthetic page table", test_synth_pt, &num_failed);

  if (num_failed > 0) {
    printf("mmu tests: %d failed\r\n", num_failed);
  }
}

static void run_test(const char* name, bool (*test)(void), int* num_failed) {
  if (!test()) {
    printf("mmu test FAIL: %s\r\n", name);
    (*num_failed)++;
  }
}

static bool is_mapped(pagetable_t pt, virt_addr_t va) {
  phys_addr_t pa;
  return pt_get_last_level_entry(pt, va) != nullptr || pt_translate_va(pt, va, &pa) == 0;
}

static bool translates_to(pagetable_t pt, virt_addr_t va, phys_addr_t expected_pa) {
  phys_addr_t pa = 0;
  if (pt_translate_va(pt, va, &pa) < 0) return false;
  return pa == expected_pa;
}

static pagetable_t create_pt_with_map_cases(void) {
  pagetable_t pt = pt_create();
  if (!pt) return nullptr;

  for (uint64 i = 0; i < NUM_MAP_CASES; i++) {
    if (pt_map_va_to_pa(pt, map_cases[i].va, map_cases[i].pa, map_cases[i].attr) < 0) {
      return nullptr;
    }
  }

  return pt;
}

static bool test_map(void) {
  uint64 nfree_before = kalloc_nfree();

  pagetable_t pt = pt_create();
  EXPECT(pt != nullptr);

  for (uint64 i = 0; i < NUM_MAP_CASES; i++) {
    EXPECT(pt_map_va_to_pa(pt, map_cases[i].va, map_cases[i].pa, map_cases[i].attr) == 0);
  }

  EXPECT(nfree_before - kalloc_nfree() == 1 + NUM_MAP_CASE_TABLES);

  return true;
}

static bool test_walk_and_translate(void) {
  pagetable_t pt = create_pt_with_map_cases();
  EXPECT(pt != nullptr);

  for (uint64 i = 0; i < NUM_MAP_CASES; i++) {
    virt_addr_t va = map_cases[i].va;
    phys_addr_t pa = map_cases[i].pa;

    pt_entry_t* entry = pt_get_last_level_entry(pt, va);
    EXPECT(entry != nullptr);
    EXPECT(*entry == (pa | map_cases[i].attr));
    EXPECT(pt_get_last_level_entry(pt, va + 0x123) == entry);

    EXPECT(translates_to(pt, va, pa));
    EXPECT(translates_to(pt, va + 0x123, pa + 0x123));
    EXPECT(translates_to(pt, va + PAGE_SIZE - 1, pa + PAGE_SIZE - 1));
  }

  for (uint64 i = 0; i < NUM_UNMAPPED_VAS; i++) {
    phys_addr_t pa;
    EXPECT(pt_get_last_level_entry(pt, unmapped_vas[i]) == nullptr);
    EXPECT(pt_translate_va(pt, unmapped_vas[i], &pa) < 0);
  }

  return true;
}

static bool test_reject_invalid(void) {
  virt_addr_t va = 0x400000;
  phys_addr_t pa = 0x0A000000;
  phys_addr_t other_pa = 0x0B000000;

  pagetable_t pt = pt_create();
  EXPECT(pt != nullptr);
  EXPECT(pt_map_va_to_pa(pt, va, pa, DESC_DATA_PAGE_ATTR) == 0);

  uint64 nfree_before = kalloc_nfree();

  // duplicate
  EXPECT(pt_map_va_to_pa(pt, va, other_pa, DESC_CODE_PAGE_ATTR) < 0);
  pt_entry_t* entry = pt_get_last_level_entry(pt, va);
  EXPECT(entry != nullptr);
  EXPECT(*entry == (pa | DESC_DATA_PAGE_ATTR));
  EXPECT(translates_to(pt, va, pa));

  // unaligned va, unaligned pa
  EXPECT(pt_map_va_to_pa(pt, 0x500123, other_pa, DESC_DATA_PAGE_ATTR) < 0);
  EXPECT(pt_map_va_to_pa(pt, 0x500000, other_pa + 1, DESC_DATA_PAGE_ATTR) < 0);
  EXPECT(!is_mapped(pt, 0x500000));

  // bits 63:48 set
  EXPECT(pt_map_va_to_pa(pt, (1UL << 48) | 0x500000, other_pa, DESC_DATA_PAGE_ATTR) < 0);
  EXPECT(pt_map_va_to_pa(pt, (1UL << 63) | 0x500000, other_pa, DESC_DATA_PAGE_ATTR) < 0);
  EXPECT(!is_mapped(pt, 0x500000));

  // invalid mapping in a region that has no tables yet
  EXPECT(pt_map_va_to_pa(pt, 0x8000000000, other_pa + 1, DESC_DATA_PAGE_ATTR) < 0);
  EXPECT(!is_mapped(pt, 0x8000000000));

  EXPECT(kalloc_nfree() == nfree_before);

  return true;
}

// leaves 2 free pages, then adds a mapping that needs 3 new tables
static bool test_no_leak_on_failed_alloc(void) {
  virt_addr_t va = 0x8000000000;
  phys_addr_t pa = 0x0A000000;

  pagetable_t pt = pt_create();
  EXPECT(pt != nullptr);

  uint64 nfree_before = kalloc_nfree();
  EXPECT(nfree_before > 2);

  void** held_pages = nullptr;
  for (uint64 i = 0; i < nfree_before - 2; i++) {
    void** page = kalloc();
    if (!page) break;
    *page = held_pages;
    held_pages = page;
  }

  uint64 nfree_low = kalloc_nfree();
  int map_result = pt_map_va_to_pa(pt, va, pa, DESC_DATA_PAGE_ATTR);
  uint64 nfree_after_map = kalloc_nfree();
  pt_entry_t top_level_entry = pt[pt_get_index(va, 0)];
  bool mapped = is_mapped(pt, va);

  while (held_pages) {
    void** next = *held_pages;
    kfree(held_pages);
    held_pages = next;
  }

  EXPECT(nfree_low == 2);
  EXPECT(map_result < 0);
  EXPECT(nfree_after_map == nfree_low);
  EXPECT(top_level_entry == 0);
  EXPECT(!mapped);
  EXPECT(kalloc_nfree() == nfree_before);

  EXPECT(pt_map_va_to_pa(pt, va, pa, DESC_DATA_PAGE_ATTR) == 0);
  EXPECT(translates_to(pt, va, pa));

  return true;
}

static bool test_map_range(void) {
  // 3 pages across two last-level tables: [0, 0, 2, 511], [0, 0, 3, 0], [0, 0, 3, 1]
  virt_addr_t va = 0x5FF000;
  phys_addr_t pa = 0x0A000000;
  uint64 num_pages = 3;

  pagetable_t pt = pt_create();
  EXPECT(pt != nullptr);
  EXPECT(pt_map_va_range_to_pa_range(pt, va, pa, DESC_DATA_PAGE_ATTR, num_pages * PAGE_SIZE) == 0);

  for (uint64 i = 0; i < num_pages; i++) {
    pt_entry_t* entry = pt_get_last_level_entry(pt, va + i * PAGE_SIZE);
    EXPECT(entry != nullptr);
    EXPECT(*entry == ((pa + i * PAGE_SIZE) | DESC_DATA_PAGE_ATTR));
    EXPECT(translates_to(pt, va + i * PAGE_SIZE + 0x10, pa + i * PAGE_SIZE + 0x10));
  }

  EXPECT(!is_mapped(pt, va - PAGE_SIZE));
  EXPECT(!is_mapped(pt, va + num_pages * PAGE_SIZE));

  // size is not a multiple of the page size, unaligned va, unaligned pa
  EXPECT(pt_map_va_range_to_pa_range(pt, 0x800000, pa, DESC_DATA_PAGE_ATTR, PAGE_SIZE + 1) < 0);
  EXPECT(pt_map_va_range_to_pa_range(pt, 0x800001, pa, DESC_DATA_PAGE_ATTR, PAGE_SIZE) < 0);
  EXPECT(pt_map_va_range_to_pa_range(pt, 0x800000, pa + 1, DESC_DATA_PAGE_ATTR, PAGE_SIZE) < 0);
  EXPECT(!is_mapped(pt, 0x800000));

  // second page of this range is already mapped
  EXPECT(pt_map_va_range_to_pa_range(pt, va - PAGE_SIZE, pa, DESC_DATA_PAGE_ATTR, 2 * PAGE_SIZE) < 0);
  EXPECT(translates_to(pt, va, pa));

  return true;
}

static bool test_synth_pt(void) {
  const struct synth_pt_case* cases;
  uint64 num_cases;
  pagetable_t pt = mmu_test_generate_synth_pt(&cases, &num_cases);

  uint64 num_failed = 0;
  for (uint64 i = 0; i < num_cases; i++) {
    pt_entry_t* entry = pt_get_last_level_entry(pt, cases[i].va);
    phys_addr_t pa = 0;
    int translate_result = pt_translate_va(pt, cases[i].va, &pa);

    bool walk_ok, translate_ok;
    if (cases[i].mapped) {
      walk_ok = entry != nullptr && *entry == cases[i].desc;
      translate_ok = translate_result == 0 && pa == cases[i].pa;
    } else {
      walk_ok = entry == nullptr;
      translate_ok = translate_result < 0;
    }

    if (!walk_ok || !translate_ok) {
      printf("  synth case %lu (%s), va %p:%s%s\r\n", i, cases[i].what, (void*) cases[i].va,
        walk_ok ? "" : " walk wrong", translate_ok ? "" : " translate wrong");
      num_failed++;
    }
  }

  return num_failed == 0;
}
