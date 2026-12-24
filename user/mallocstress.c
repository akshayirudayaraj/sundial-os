// mallocstress.c - malloc() and free() from several threads at once.
//
// Run `mallocstress` from the shell. Four workers allocate, fill, check and
// free blocks in tight loops. They never yield, so only the timer switches
// between them, often in the middle of malloc() or free(). Without a lock in
// the allocator, two threads get the same memory or the block list breaks.
//
// Prints one line per check and a final "MALLOCSTRESS DONE: <n> failed".

#include "u_common.h"
#include "u_malloc.h"

#define NWORKERS 4
#define ROUNDS 1500
#define BLOCKS 24      // blocks one worker holds at a time
#define MAX_SIZE 1500

static int failed;

static void check(int ok, const char* what) {
  printf("%s: %s\r\n", ok ? "ok  " : "FAIL", what);
  if (!ok) failed++;
}

struct job {
  int index;
  volatile uint64 rounds_done;
  volatile uint64 null_blocks;     // malloc returned null
  volatile uint64 bad_align;       // pointer not a multiple of 16
  volatile uint64 bad_bytes;       // a block did not hold what this worker wrote
  volatile uint64 bad_free;        // free returned an error
  volatile uint64 done;
};

static struct job jobs[NWORKERS];

static uint32 next_rand(uint32* state) {
  *state = *state * 1664525u + 1013904223u;
  return *state >> 8;
}

static void worker(void* arg) {
  struct job* j = (struct job*)arg;
  uint32 rng = 12345u + 7919u * (uint32)j->index;
  uint8* block[BLOCKS];
  uint32 size[BLOCKS];

  for (int round = 0; round < ROUNDS; round++) {
    // allocate and fill: the fill byte depends on the worker, round and block
    for (int b = 0; b < BLOCKS; b++) {
      size[b] = 1 + next_rand(&rng) % MAX_SIZE;
      block[b] = malloc(size[b]);
      if (block[b] == nullptr) { j->null_blocks++; continue; }
      if ((uint64)block[b] % 16 != 0) j->bad_align++;
      uint8 fill = (uint8)(j->index * 61 + round * 7 + b);
      for (uint32 i = 0; i < size[b]; i++) block[b][i] = fill;
    }

    // check every block, then free them, odd ones first
    for (int b = 0; b < BLOCKS; b++) {
      if (block[b] == nullptr) continue;
      uint8 fill = (uint8)(j->index * 61 + round * 7 + b);
      for (uint32 i = 0; i < size[b]; i++) {
        if (block[b][i] != fill) { j->bad_bytes++; break; }
      }
    }
    for (int pass = 1; pass >= 0; pass--) {
      for (int b = 0; b < BLOCKS; b++) {
        if (b % 2 != pass || block[b] == nullptr) continue;
        if (free(block[b]) != 0) j->bad_free++;
      }
    }
    j->rounds_done++;
  }

  j->done = 1;
  thread_exit();
}

int main(void) {
  uint64 start_ms = ticks();
  uint8* brk_before = sbrk(0);

  int tids[NWORKERS];
  int created = 1;
  for (int i = 0; i < NWORKERS; i++) {
    jobs[i].index = i;
    tids[i] = thread_create(worker, &jobs[i]);
    created &= (tids[i] > 0);
  }
  check(created, "created the workers");

  int joined = 1;
  for (int i = 0; i < NWORKERS; i++) joined &= (thread_join(tids[i]) == 0);
  check(joined, "joined the workers");

  uint64 rounds = 0, nulls = 0, align = 0, bytes = 0, frees = 0, done = 0;
  for (int i = 0; i < NWORKERS; i++) {
    printf("mallocstress: worker %d: %d rounds, %d null, %d misaligned, %d corrupt, %d bad free\r\n",
           i, (int)jobs[i].rounds_done, (int)jobs[i].null_blocks, (int)jobs[i].bad_align,
           (int)jobs[i].bad_bytes, (int)jobs[i].bad_free);
    rounds += jobs[i].rounds_done;
    nulls += jobs[i].null_blocks;
    align += jobs[i].bad_align;
    bytes += jobs[i].bad_bytes;
    frees += jobs[i].bad_free;
    done += jobs[i].done;
  }
  check(done == NWORKERS && rounds == NWORKERS * ROUNDS, "every worker finished all rounds");
  check(nulls == 0, "malloc never returned null");
  check(align == 0, "every pointer is a multiple of 16");
  check(bytes == 0, "no block was changed by another thread");
  check(frees == 0, "free never returned an error");

  // the list is still sound: all memory is free again, so one block as large
  // as everything the workers held at once fits without new heap
  uint8* brk_after = sbrk(0);
  uint64 grown = (uint64)(brk_after - brk_before);
  printf("mallocstress: heap grew by %d KiB\r\n", (int)(grown / 1024));
  check(grown <= (uint64)NWORKERS * BLOCKS * (MAX_SIZE + 32) + 4096, "the heap did not grow past what the workers held at once");
  uint8* big = malloc(grown / 2);
  check(big != nullptr && (uint8*)sbrk(0) == brk_after, "half the heap fits in one block with no new heap (blocks merged)");
  if (big != nullptr) {
    for (uint64 i = 0; i < grown / 2; i += 512) big[i] = 0xa5;
    check(free(big) == 0, "the block can be freed");
  }

  printf("mallocstress: %d ms\r\n", (int)(ticks() - start_ms));
  printf("MALLOCSTRESS DONE: %d failed\r\n", failed);
  return failed;
}
