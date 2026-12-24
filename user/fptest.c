// fptest.c - are the floating point / SIMD registers kept for each thread?
//
// Run `fptest` from the shell. Three workers each load their own pattern into
// all 32 vector registers (v0-v31) and into FPCR and FPSR, then let other
// threads run, then read everything back. A value that changed means the
// kernel gave this thread another thread's registers.
//
// Each round lets the other threads run in one of two ways:
//   - "timer": spin on general registers only, so only the timer preempts
//   - "yield": make yield() system calls, so every round switches threads
//
// Prints one line per check and a final "FPTEST DONE: <n> failed".
// Before the kernel saves and restores this state, most checks fail.

#include "u_common.h"

#define NWORKERS 3
#define TIMER_ROUNDS 30
#define TIMER_SPINS 20000000UL
#define YIELD_ROUNDS 300
#define YIELDS_PER_ROUND 4UL

static int failed;

static void check(int ok, const char* what) {
  printf("%s: %s\r\n", ok ? "ok  " : "FAIL", what);
  if (!ok) failed++;
}

#define LD(a, b, off) "ldp q" #a ", q" #b ", [%[in], #" #off "]\n"
#define ST(a, b, off) "stp q" #a ", q" #b ", [%[out], #" #off "]\n"
#define LOAD_ALL                                                              \
  LD(0, 1, 0) LD(2, 3, 32) LD(4, 5, 64) LD(6, 7, 96) LD(8, 9, 128)            \
  LD(10, 11, 160) LD(12, 13, 192) LD(14, 15, 224) LD(16, 17, 256)             \
  LD(18, 19, 288) LD(20, 21, 320) LD(22, 23, 352) LD(24, 25, 384)             \
  LD(26, 27, 416) LD(28, 29, 448) LD(30, 31, 480)
#define STORE_ALL                                                             \
  ST(0, 1, 0) ST(2, 3, 32) ST(4, 5, 64) ST(6, 7, 96) ST(8, 9, 128)            \
  ST(10, 11, 160) ST(12, 13, 192) ST(14, 15, 224) ST(16, 17, 256)             \
  ST(18, 19, 288) ST(20, 21, 320) ST(22, 23, 352) ST(24, 25, 384)             \
  ST(26, 27, 416) ST(28, 29, 448) ST(30, 31, 480)
#define ALL_VREGS                                                             \
  "v0", "v1", "v2", "v3", "v4", "v5", "v6", "v7", "v8", "v9", "v10", "v11",   \
  "v12", "v13", "v14", "v15", "v16", "v17", "v18", "v19", "v20", "v21",       \
  "v22", "v23", "v24", "v25", "v26", "v27", "v28", "v29", "v30", "v31"

struct fp_regs {
  uint64 fpcr;
  uint64 fpsr;
};

// Load v0-v31 from `in` and FPCR/FPSR from `set`, spin `spins` times using
// general registers only, then store v0-v31 to `out` and return FPCR/FPSR.
// All of it is one block of assembly, so the compiler cannot use a vector
// register in between.
static struct fp_regs hold_while_spinning(const uint8* in, uint8* out, uint64 spins, struct fp_regs set) {
  struct fp_regs got;
  __asm__ volatile(
      LOAD_ALL
      "msr fpcr, %[ci]\n"
      "msr fpsr, %[si]\n"
      "1: subs %[n], %[n], #1\n"
      "b.ne 1b\n"
      STORE_ALL
      "mrs %[co], fpcr\n"
      "mrs %[so], fpsr\n"
      : [n] "+r"(spins), [co] "=&r"(got.fpcr), [so] "=&r"(got.fpsr)
      : [in] "r"(in), [out] "r"(out), [ci] "r"(set.fpcr), [si] "r"(set.fpsr)
      : ALL_VREGS, "cc", "memory");
  return got;
}

// The same, but between load and store it makes `yields` yield() system calls
// (svc #0 is SYS_yield; the kernel returns its result in x0).
static struct fp_regs hold_while_yielding(const uint8* in, uint8* out, uint64 yields, struct fp_regs set) {
  struct fp_regs got;
  __asm__ volatile(
      LOAD_ALL
      "msr fpcr, %[ci]\n"
      "msr fpsr, %[si]\n"
      "1: svc #0\n"
      "subs %[n], %[n], #1\n"
      "b.ne 1b\n"
      STORE_ALL
      "mrs %[co], fpcr\n"
      "mrs %[so], fpsr\n"
      : [n] "+r"(yields), [co] "=&r"(got.fpcr), [so] "=&r"(got.fpsr)
      : [in] "r"(in), [out] "r"(out), [ci] "r"(set.fpcr), [si] "r"(set.fpsr)
      : ALL_VREGS, "x0", "cc", "memory");
  return got;
}

static struct fp_regs read_fp_regs(void) {
  struct fp_regs got;
  __asm__ volatile("mrs %[c], fpcr\nmrs %[s], fpsr\n" : [c] "=r"(got.fpcr), [s] "=r"(got.fpsr));
  return got;
}

static void write_fp_regs(struct fp_regs set) {
  __asm__ volatile("msr fpcr, %[c]\nmsr fpsr, %[s]\n" : : [c] "r"(set.fpcr), [s] "r"(set.fpsr));
}

struct job {
  int index;
  struct fp_regs at_start;        // FPCR/FPSR when the thread first ran
  volatile uint64 timer_rounds, timer_bad_v, timer_bad_fpcr, timer_bad_fpsr;
  volatile uint64 yield_rounds, yield_bad_v, yield_bad_fpcr, yield_bad_fpsr;
  volatile int first_bad_reg;     // first vector register seen wrong, or -1
  volatile uint64 first_bad_got;  // its high 64 bits: top byte 0xa0 + worker, next byte the register
  volatile uint64 first_bad_want;
  volatile uint64 done;
};

static struct job jobs[NWORKERS];

static uint64 low64(const uint8* p) {
  uint64 v = 0;
  for (int i = 7; i >= 0; i--) v = (v << 8) | p[i];
  return v;
}

// Returns the number of vector registers that differ, and notes the first.
static int compare(struct job* j, const uint8* in, const uint8* out) {
  int bad = 0;
  for (int r = 0; r < 32; r++) {
    int same = 1;
    for (int b = 0; b < 16; b++) same &= (in[r * 16 + b] == out[r * 16 + b]);
    if (!same) {
      if (bad == 0 && j->first_bad_reg < 0) {
        j->first_bad_reg = r;
        j->first_bad_got = low64(out + r * 16 + 8);
        j->first_bad_want = low64(in + r * 16 + 8);
      }
      bad++;
    }
  }
  return bad;
}

static void worker(void* arg) {
  struct job* j = (struct job*)arg;
  j->at_start = read_fp_regs();
  j->first_bad_reg = -1;

  static uint8 in_all[NWORKERS][512] __attribute__((aligned(16)));
  static uint8 out_all[NWORKERS][512] __attribute__((aligned(16)));
  uint8* in = in_all[j->index];
  uint8* out = out_all[j->index];

  // every worker has its own FPCR (rounding mode, flush-to-zero) and FPSR
  // (sticky exception flags) values, none of them zero
  struct fp_regs set;
  set.fpcr = ((uint64)((j->index + 1) & 3) << 22) | ((uint64)(j->index & 1) << 24);
  set.fpsr = (uint64)((j->index * 5 + 3) & 0x1f);

  for (int round = 0; round < TIMER_ROUNDS + YIELD_ROUNDS; round++) {
    // byte b of register r: high nibble of byte 15 is the worker, so a wrong
    // value shows whose register it was
    for (int r = 0; r < 32; r++) {
      for (int b = 0; b < 16; b++) in[r * 16 + b] = (uint8)(r * 8 + b + round);
      in[r * 16 + 15] = (uint8)(0xa0 + j->index);
      in[r * 16 + 14] = (uint8)r;
    }
    for (int i = 0; i < 512; i++) out[i] = 0;

    int timer = (round < TIMER_ROUNDS);
    struct fp_regs got = timer ? hold_while_spinning(in, out, TIMER_SPINS, set)
                               : hold_while_yielding(in, out, YIELDS_PER_ROUND, set);
    int bad_v = compare(j, in, out) != 0;
    if (timer) {
      j->timer_rounds++;
      j->timer_bad_v += bad_v;
      j->timer_bad_fpcr += (got.fpcr != set.fpcr);
      j->timer_bad_fpsr += (got.fpsr != set.fpsr);
    } else {
      j->yield_rounds++;
      j->yield_bad_v += bad_v;
      j->yield_bad_fpcr += (got.fpcr != set.fpcr);
      j->yield_bad_fpsr += (got.fpsr != set.fpsr);
    }
  }

  j->done = 1;
  thread_exit();
}

// Float math in plain C. Results are compared as scaled integers, because
// printf has no %f.
static void float_checks(void) {
  volatile float a = 1.5f, b = 2.25f;
  volatile double third = 1.0 / 3.0;
  volatile float sum = 0.0f;
  for (int i = 1; i <= 100; i++) sum += (float)i * 0.5f;
  int product_milli = (int)(a * b * 1000.0f);
  int third_micro = (int)(third * 1000000.0);
  printf("fptest: 1.5 * 2.25 = %d / 1000, 1/3 = %d / 1000000, sum = %d\r\n", product_milli, third_micro, (int)sum);
  check(product_milli == 3375, "float multiply: 1.5 * 2.25 is 3.375");
  check(third_micro == 333333, "double divide: 1/3 is 0.333333");
  check((int)sum == 2525, "float loop: sum of i/2 for i = 1..100 is 2525");
  check(a < b && !(b < a), "float compare");
}

int main(void) {
  // main never sets these, so they must still be the same at the end
  struct fp_regs zero = {0, 0};
  write_fp_regs(zero);
  struct fp_regs main_before = read_fp_regs();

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

  struct fp_regs main_after = read_fp_regs();

  uint64 t_rounds = 0, t_v = 0, t_c = 0, t_s = 0, y_rounds = 0, y_v = 0, y_c = 0, y_s = 0, done = 0;
  int fresh = 1;
  for (int i = 0; i < NWORKERS; i++) {
    struct job* j = &jobs[i];
    printf("fptest: worker %d timer rounds %d: wrong v %d, fpcr %d, fpsr %d; yield rounds %d: wrong v %d, fpcr %d, fpsr %d\r\n",
           i, (int)j->timer_rounds, (int)j->timer_bad_v, (int)j->timer_bad_fpcr, (int)j->timer_bad_fpsr,
           (int)j->yield_rounds, (int)j->yield_bad_v, (int)j->yield_bad_fpcr, (int)j->yield_bad_fpsr);
    if (j->first_bad_reg >= 0)
      printf("fptest: worker %d first wrong register v%d: high half %p, expected %p (top byte is 0xa0 + owner)\r\n",
             i, j->first_bad_reg, j->first_bad_got, j->first_bad_want);
    printf("fptest: worker %d started with FPCR %p, FPSR %p\r\n", i, j->at_start.fpcr, j->at_start.fpsr);
    t_rounds += j->timer_rounds; t_v += j->timer_bad_v; t_c += j->timer_bad_fpcr; t_s += j->timer_bad_fpsr;
    y_rounds += j->yield_rounds; y_v += j->yield_bad_v; y_c += j->yield_bad_fpcr; y_s += j->yield_bad_fpsr;
    done += j->done;
    fresh &= (j->at_start.fpcr == 0 && j->at_start.fpsr == 0);
  }
  check(done == NWORKERS && t_rounds == NWORKERS * TIMER_ROUNDS && y_rounds == NWORKERS * YIELD_ROUNDS,
        "every worker finished all rounds");
  check(t_v == 0, "timer preemption: v0-v31 kept their values");
  check(t_c == 0, "timer preemption: FPCR kept its value");
  check(t_s == 0, "timer preemption: FPSR kept its value");
  check(y_v == 0, "yield system call: v0-v31 kept their values");
  check(y_c == 0, "yield system call: FPCR kept its value");
  check(y_s == 0, "yield system call: FPSR kept its value");
  check(fresh, "a new thread starts with FPCR 0 and FPSR 0");
  printf("fptest: main FPCR %p -> %p, FPSR %p -> %p\r\n", main_before.fpcr, main_after.fpcr, main_before.fpsr, main_after.fpsr);
  check(main_after.fpcr == main_before.fpcr && main_after.fpsr == main_before.fpsr,
        "the workers did not change main's FPCR and FPSR");

  float_checks();

  printf("FPTEST DONE: %d failed\r\n", failed);
  return failed;
}
