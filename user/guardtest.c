// guardtest.c - test of the guard page below a thread's stack.
//
// Run `guardtest` from the shell. A worker first writes the lowest byte of
// its stack, which must work. Then it recurses until it has used more than
// its whole stack. The first write below the stack must fault, and the
// kernel must kill the process.
//
// Pass: the "ok" lines, then the kernel's kill message, and no line that
// starts with "FAIL". The test cannot print a final line itself, because a
// pass ends the process.

#include "u_common.h"

#define PAGE 4096UL
#define STACK_TOP 0x800000000000UL   // USER_STACK_TOP in kernel/memlayout.h
#define STACK_SIZE 0x20000UL         // USER_STACK_SIZE
#define FRAME 1024UL                 // stack bytes each call uses, at least
#define REPORT (16 * 1024UL)

static void check(int ok, const char* what) {
  printf("%s: %s\r\n", ok ? "ok  " : "FAIL", what);
}

static volatile uint64 stack_top;   // top of the worker's stack region
static volatile uint64 next_report; // stack use at which to print next

// Uses FRAME bytes of stack on each call and goes down `depth` calls.
static uint64 overflow(uint64 depth) {
  volatile uint8 pad[FRAME];
  pad[0] = (uint8)depth;
  uint64 used = stack_top - (uint64)&pad[0];
  if (used >= next_report) {
    printf("guardtest: used %d KiB of stack, at %p\r\n", (int)(used / 1024), (uint64)&pad[0]);
    next_report += REPORT;
  }
  if (depth == 0) return pad[0];
  return overflow(depth - 1) + pad[0];
}

static void worker(void* arg) {
  (void)arg;
  volatile int local = 0;
  int tid = getpid();
  uint64 top = STACK_TOP - (uint64)tid * (STACK_SIZE + PAGE);
  uint64 bottom = top - STACK_SIZE;
  uint64 here = (uint64)&local;
  printf("guardtest: worker tid %d, stack %p to %p, local at %p\r\n", tid, bottom, top, here);

  int in_region = (here >= bottom && here < top);
  check(in_region, "the worker runs on the stack region for its id");
  if (!in_region) {
    printf("FAIL: cannot find the stack, so the guard page was not tested\r\n");
    thread_exit();
  }

  // the whole stack is usable, down to its lowest byte
  volatile uint8* lowest = (volatile uint8*)bottom;
  *lowest = 0x5a;
  check(*lowest == 0x5a, "the lowest byte of the stack is mapped");

  printf("guardtest: guard page is %p to %p\r\n", bottom - PAGE, bottom);
  printf("guardtest: now using more than the whole stack; the kernel must kill this process\r\n");
  stack_top = top;
  next_report = REPORT;
  uint64 r = overflow(4 * STACK_SIZE / FRAME);

  printf("FAIL: used %d KiB of a %d KiB stack with no fault (result %d)\r\n",
         (int)(4 * STACK_SIZE / 1024), (int)(STACK_SIZE / 1024), (int)r);
  thread_exit();
}

int main(void) {
  int tid = thread_create(worker, nullptr);
  check(tid > 0, "thread_create");
  if (tid > 0) thread_join(tid);
  printf("FAIL: the process is still alive after the stack overflow\r\n");
  return 1;
}
