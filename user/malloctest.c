// malloctest.c
//
// Run `malloctest` from the shell. It prints one line per check and a final
// "MALLOCTEST DONE: <n> failed" line. If that line never appears, the
// process was killed: the last "..." line printed names the case.
//
// The tests assume that only malloc() moves the break, so sbrk(0) is the end
// of the allocator's heap.

#include "u_common.h"
#include "u_malloc.h"

#define PAGE 4096UL
#define MIB (1024UL * 1024UL)
#define HDR 16UL  // sizeof(header_t)

static int failed;

static void check(int ok, const char* what) {
  printf("%s: %s\r\n", ok ? "ok  " : "FAIL", what);
  if (!ok) failed++;
}

static uint64 brk_now(void) { return (uint64)sbrk(0); }

// xorshift pseudo-random numbers, fixed seed: every run is the same
static uint64 rng_state = 0x9e3779b97f4a7c15UL;
static uint64 rnd(void) {
  rng_state ^= rng_state << 13;
  rng_state ^= rng_state >> 7;
  rng_state ^= rng_state << 17;
  return rng_state;
}

static void fill(uint8* p, uint64 n, uint64 tag) {
  for (uint64 i = 0; i < n; i++) p[i] = (uint8)(tag * 31 + i);
}

static int verify(const uint8* p, uint64 n, uint64 tag) {
  for (uint64 i = 0; i < n; i++)
    if (p[i] != (uint8)(tag * 31 + i)) return 0;
  return 1;
}

#define SLOTS 256
static uint8* slot_ptr[SLOTS];
static uint64 slot_len[SLOTS];

// Random malloc/free with a data pattern in every live block.
static void stress(int ops, uint64 max_len, const char* what) {
  int ok = 1, aligned = 1, in_heap = 1, frees_ok = 1;
  for (int i = 0; i < SLOTS; i++) slot_ptr[i] = nullptr;

  for (int op = 0; op < ops; op++) {
    int s = rnd() % SLOTS;
    if (slot_ptr[s] != nullptr) {
      ok &= verify(slot_ptr[s], slot_len[s], s);
      frees_ok &= (free(slot_ptr[s]) == 0);
      slot_ptr[s] = nullptr;
    } else {
      uint64 len = 1 + rnd() % max_len;
      if (rnd() % 16 == 0) len *= 8;  // some larger blocks
      uint8* p = malloc(len);
      if (p == nullptr) { ok = 0; break; }
      aligned &= (((uint64)p % 16) == 0);
      in_heap &= ((uint64)p + len <= brk_now());
      fill(p, len, s);
      slot_ptr[s] = p;
      slot_len[s] = len;
    }
  }
  // every block that is still live must hold its own data
  for (int s = 0; s < SLOTS; s++) {
    if (slot_ptr[s] == nullptr) continue;
    ok &= verify(slot_ptr[s], slot_len[s], s);
    frees_ok &= (free(slot_ptr[s]) == 0);
    slot_ptr[s] = nullptr;
  }
  printf("  (%s)\r\n", what);
  check(ok, "stress: no block was overwritten by another");
  check(aligned, "stress: every pointer is 16-byte aligned");
  check(in_heap, "stress: every block ends below the break");
  check(frees_ok, "stress: every free returned 0");
}

int main(void) {
  printf("malloctest: break at start %p\r\n", brk_now());

  // --- argument edge cases ---
  check(malloc(0) == nullptr, "malloc(0) returns null");
  check(free(nullptr) == -1, "free(null) returns -1 and does not crash");
  uint8* a = malloc(100);
  check(a != nullptr, "malloc(100) works");
  check(free(a + 8) == -1, "free of a misaligned pointer returns -1");
  check(free(a) == 0, "free of a valid pointer returns 0");

  // --- alignment and usable size ---
  int aligned = 1, usable = 1;
  uint8* small[64];
  for (uint64 n = 1; n <= 64; n++) {
    small[n - 1] = malloc(n);
    aligned &= (small[n - 1] != nullptr && ((uint64)small[n - 1] % 16) == 0);
    if (small[n - 1] != nullptr) fill(small[n - 1], n, n);
  }
  for (uint64 n = 1; n <= 64; n++)
    usable &= (small[n - 1] != nullptr && verify(small[n - 1], n, n));
  check(aligned, "sizes 1..64: every pointer is 16-byte aligned");
  check(usable, "sizes 1..64: every block holds its own data");
  int distinct = 1;
  for (int i = 0; i < 64; i++)
    for (int j = i + 1; j < 64; j++) distinct &= (small[i] != small[j]);
  check(distinct, "sizes 1..64: all pointers are different");
  for (int i = 0; i < 64; i++) free(small[i]);

  // --- reuse ---
  uint64 brk1 = brk_now();
  a = malloc(100);
  free(a);
  uint8* b = malloc(100);
  check(b == a, "a freed block is used again for the same size");
  free(b);
  check(brk_now() == brk1, "reuse does not grow the heap");

  // --- split ---
  // A guard block after each test region stops merges with later blocks.
  a = malloc(1024);
  uint8* guard = malloc(16);
  free(a);
  b = malloc(100);                 // takes the front of the 1024 block
  uint8* c = malloc(100);          // takes the next part
  check(b == a, "split: first piece starts at the old block");
  check(c == a + 112 + HDR, "split: second piece follows the first (112 + header)");
  check(c + 100 <= guard - HDR, "split: second piece is inside the old block");
  fill(b, 100, 1);
  fill(c, 100, 2);
  check(verify(b, 100, 1) && verify(c, 100, 2), "split: pieces do not overlap");
  free(b);
  free(c);
  free(guard);

  // --- no split when the rest is too small ---
  a = malloc(64);
  guard = malloc(16);
  fill(guard, 16, 9);
  free(a);
  b = malloc(48);  // rest is 16 bytes: no room for a header and a block
  check(b == a, "exact-ish fit takes the whole block");
  fill(b, 64, 3);  // the whole 64 bytes are ours
  check(verify(guard, 16, 9), "no-split block does not reach the next block");
  free(b);
  free(guard);

  // --- merge, freed in address order ---
  // pre_guard stops the free space before m1 from merging into it
  uint8* pre_guard = malloc(4 * MIB);  // larger than any free block: grows the heap
  uint8* m1 = malloc(MIB);
  uint8* m2 = malloc(MIB);
  uint8* m3 = malloc(MIB);
  guard = malloc(16);
  uint64 brk2 = brk_now();
  free(m1);
  free(m2);
  free(m3);
  uint8* big = malloc(2 * MIB + 512 * 1024);
  check(big == m1, "merge (freed in order): 2.5 MiB fits in three freed 1 MiB blocks");
  check(brk_now() == brk2, "merge (freed in order): heap did not grow");
  free(big);

  // --- merge, freed in reverse order ---
  m1 = malloc(MIB);
  m2 = malloc(MIB);
  m3 = malloc(MIB);
  free(m3);
  free(m2);
  free(m1);
  big = malloc(3 * MIB);
  check(big != nullptr && brk_now() == brk2, "merge (freed in reverse): 3 MiB fits, heap did not grow");
  free(big);

  // --- merge, middle block freed last ---
  m1 = malloc(MIB);
  m2 = malloc(MIB);
  m3 = malloc(MIB);
  free(m1);
  free(m3);
  free(m2);
  big = malloc(3 * MIB);
  check(big != nullptr && brk_now() == brk2, "merge (middle freed last): 3 MiB fits, heap did not grow");
  free(big);
  free(guard);
  free(pre_guard);

  // --- a used block stops a merge ---
  m1 = malloc(1024);
  m2 = malloc(1024);
  m3 = malloc(1024);
  guard = malloc(16);
  fill(m2, 1024, 5);
  free(m1);
  free(m3);
  big = malloc(2048);  // must not take m1 + m2
  check(big != m1, "a used block between two free blocks is not merged");
  check(verify(m2, 1024, 5), "the used block keeps its data");
  free(big);
  free(m2);
  free(guard);

  // --- the last block ends exactly on a page boundary ---
  // If the merge loop reads the header at the break, this faults.
  printf("... page-boundary case (a kill here means a read past the break)\r\n");
  {
    uint64 cur = brk_now();
    // payload size that puts the new break on a page boundary
    uint64 room = PAGE - (cur % PAGE);           // bytes to the next boundary
    uint64 len = room > HDR ? room - HDR : room + PAGE - HDR;
    // make sure no free block can hold it, so that the heap grows
    len += 4096 * PAGE;  // 16 MiB: more than the whole heap so far
    uint8* last = malloc(len);
    int at_boundary = (last != nullptr) && (brk_now() % PAGE == 0) &&
                      ((uint64)last + len == brk_now());
    check(at_boundary, "set up: last block ends at a page-aligned break");
    free(last);
    uint8* again = malloc(16);  // walks to the free last block
    check(again != nullptr, "malloc after the last block was freed does not fault");
    free(again);
    uint64 brk3 = brk_now();
    again = malloc(len);        // fits in the free space that ends at the break
    check(again != nullptr && brk_now() == brk3, "the freed last block is used again, heap did not grow");
    free(again);
  }

  // --- steady state: the heap does not grow ---
  brk1 = brk_now();
  int steady = 1;
  for (int i = 0; i < 2000; i++) {
    uint8* p = malloc(1 + (i * 37) % 3000);
    uint8* q = malloc(1 + (i * 91) % 500);
    steady &= (p != nullptr && q != nullptr);
    if (p) p[0] = 1;
    if (q) q[0] = 2;
    free(p);
    free(q);
  }
  check(steady && brk_now() == brk1, "2000 alloc/free pairs do not grow the heap");

  // --- large block ---
  big = malloc(8 * MIB);
  check(big != nullptr, "malloc(8 MiB) works");
  if (big) {
    for (uint64 off = 0; off < 8 * MIB; off += 1024) *(uint64*)(big + off) = off ^ 0x5a5a;
    int same = 1;
    for (uint64 off = 0; off < 8 * MIB; off += 1024) same &= (*(uint64*)(big + off) == (off ^ 0x5a5a));
    big[8 * MIB - 1] = 77;
    check(same && big[8 * MIB - 1] == 77, "8 MiB block holds its data to the last byte");
    free(big);
  }

  // --- random stress ---
  printf("... stress (slow)\r\n");
  stress(20000, 300, "20000 ops, small blocks");
  stress(10000, 6000, "10000 ops, blocks to 48 KiB");
  brk1 = brk_now();
  stress(10000, 6000, "10000 ops again");
  printf("malloctest: heap grew %d KiB in the repeat run\r\n", (int)((brk_now() - brk1) / 1024));

  // --- out of memory ---
  printf("... out of memory (slow)\r\n");
  check(malloc(200 * MIB) == nullptr, "malloc(200 MiB) returns null");
  a = malloc(1000);
  check(a != nullptr, "small malloc still works after a failed one");
  free(a);

  static uint8* mib_block[160];
  int n1 = 0;
  while (n1 < 160 && (mib_block[n1] = malloc(MIB)) != nullptr) {
    mib_block[n1][0] = (uint8)n1;
    mib_block[n1][MIB - 1] = (uint8)n1;
    n1++;
  }
  printf("malloctest: got %d blocks of 1 MiB before null\r\n", n1);
  check(n1 > 40 && n1 < 160, "1 MiB blocks until memory runs out, then null");
  int kept = 1;
  for (int i = 0; i < n1; i++)
    kept &= (mib_block[i][0] == (uint8)i && mib_block[i][MIB - 1] == (uint8)i);
  check(kept, "every 1 MiB block kept its data");
  brk1 = brk_now();
  for (int i = 0; i < n1; i++) free(mib_block[i]);

  // all of it is free and adjacent: one block of almost all the space fits
  if (n1 > 2) {
    big = malloc((uint64)(n1 - 1) * MIB);
    check(big != nullptr, "after freeing all, one block of (n-1) MiB fits (full merge)");
    check(brk_now() == brk1, "the big block did not grow the heap");
    free(big);
  }
  int n2 = 0;
  while (n2 < 160 && (mib_block[n2] = malloc(MIB)) != nullptr) n2++;
  printf("malloctest: got %d blocks of 1 MiB the second time\r\n", n2);
  check(n2 >= n1, "the same number of blocks is available again");
  for (int i = 0; i < n2; i++) free(mib_block[i]);

  printf("MALLOCTEST DONE: %d failed\r\n", failed);
  return failed;
}
