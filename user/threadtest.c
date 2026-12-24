// threadtest.c - test of thread_create(), thread_exit() and thread_join().
//
// Run `threadtest` from the shell. It prints one line per check and a final
// "THREADTEST DONE: <n> failed" line.
//
// Some workers never end. main() returns with them still alive, so the exit
// of the process must stop them and free their slots: run the test twice in
// one boot to check that.

#include "u_common.h"
#include "u_malloc.h"

#define PAGE 4096UL
#define STACK_TOP 0x800000000000UL   // USER_STACK_TOP in kernel/memlayout.h
#define STACK_SIZE 0x20000UL         // USER_STACK_SIZE
#define NWORKERS 3
#define MAGIC 0x5eed5eedUL

static int failed;

static void check(int ok, const char* what) {
  printf("%s: %s\r\n", ok ? "ok  " : "FAIL", what);
  if (!ok) failed++;
}

struct job {
  int index;
  uint8* heap_buf;                 // from malloc in main
  volatile uint64 started;         // set by the worker
  volatile uint64 saw_magic;       // the global the worker read
  volatile uint64 stack_addr;      // address of a local in the worker
  volatile uint64 stack_ok;        // worker used 96 KiB of stack
  volatile uint64 count;           // goes up while the worker runs
  volatile void* arg_seen;         // the argument the worker got
};

static volatile uint64 shared_magic;
static struct job jobs[NWORKERS];
static volatile uint64 idlers_started;

// Touch `bytes` of stack, one page at a time, and read it back.
static uint64 use_stack(uint64 bytes) {
  volatile uint8 big[bytes];
  for (uint64 off = 0; off < bytes; off += PAGE) big[off] = (uint8)(off / PAGE + 1);
  big[bytes - 1] = 0xee;
  uint64 ok = (big[bytes - 1] == 0xee);
  for (uint64 off = 0; off < bytes - 1; off += PAGE) ok &= (big[off] == (uint8)(off / PAGE + 1));
  return ok;
}

static void worker(void* arg) {
  struct job* j = (struct job*)arg;
  volatile int local = 0;
  j->arg_seen = arg;
  j->stack_addr = (uint64)&local;
  j->saw_magic = shared_magic;
  j->stack_ok = use_stack(96 * 1024);
  for (int i = 0; i < 64; i++) j->heap_buf[i] = (uint8)(j->index * 16 + i);
  j->started = 1;
  for (;;) j->count++;  // never yields: only the timer can stop it
}

static volatile uint64 short_ran;

// Sets a flag and ends. Code after thread_exit() must never run.
static void short_worker(void* arg) {
  short_ran = (uint64)arg;
  thread_exit();
  short_ran = 0xdead;
}

// The kernel's state name for a thread id, or "?" if it is not listed.
static const char* state_of(int tid) {
  static struct proc_info infos[32];
  int n = process_info(infos, 32);
  for (int i = 0; i < n; i++)
    if (infos[i].pid == tid) return infos[i].state;
  return "?";
}

static volatile uint64 slow_done;

// Runs for a while without yielding, then ends.
static void slow_worker(void* arg) {
  for (volatile uint64 spin = 0; spin < (uint64)arg; spin++) {}
  slow_done++;
  thread_exit();
}

static volatile uint64 quick_sum;

static void quick_worker(void* arg) {
  quick_sum += (uint64)arg;
  thread_exit();
}

static int str_eq(const char* a, const char* b) {
  while (*a && *a == *b) a++, b++;
  return *a == *b;
}

static void idler(void* arg) {
  (void)arg;
  idlers_started++;
  for (;;) yield();
}

// Spin until *flag is not zero, or give up. Returns 1 if it was set.
static int wait_for(volatile uint64* flag) {
  for (uint64 spin = 0; spin < 400000000UL; spin++) {
    if (*flag) return 1;
  }
  return 0;
}

int main(void) {
  volatile int main_local = 0;
  int my_pid = getpid();
  printf("threadtest: main thread pid %d, stack near %p\r\n", my_pid, (uint64)&main_local);

  shared_magic = MAGIC;
  int tids[NWORKERS];
  int created = 1, distinct = 1;
  for (int i = 0; i < NWORKERS; i++) {
    jobs[i].index = i;
    jobs[i].heap_buf = malloc(64);
    tids[i] = thread_create(worker, &jobs[i]);
    printf("threadtest: worker %d has tid %d\r\n", i, tids[i]);
    created &= (tids[i] > 0);
    distinct &= (tids[i] != my_pid);
    for (int k = 0; k < i; k++) distinct &= (tids[i] != tids[k]);
  }
  check(created, "thread_create returns a positive id for each worker");
  check(distinct, "ids are different from each other and from main");
  check(getpid() == my_pid, "main keeps its own pid");

  // main never yields here: the workers can only run if the timer preempts it
  int all_started = 1;
  for (int i = 0; i < NWORKERS; i++) all_started &= wait_for(&jobs[i].started);
  check(all_started, "every worker ran (main was preempted)");

  int args_ok = 1, magic_ok = 1, stacks_ok = 1, region_ok = 1, apart = 1, heap_ok = 1;
  for (int i = 0; i < NWORKERS; i++) {
    args_ok &= (jobs[i].arg_seen == &jobs[i]);
    magic_ok &= (jobs[i].saw_magic == MAGIC);
    stacks_ok &= (jobs[i].stack_ok == 1);
    // the kernel puts the stack of slot k below USER_STACK_TOP - k * (size + guard page)
    uint64 top = STACK_TOP - (uint64)tids[i] * (STACK_SIZE + PAGE);
    region_ok &= (jobs[i].stack_addr < top && jobs[i].stack_addr >= top - STACK_SIZE);
    printf("threadtest: worker %d stack near %p (expected below %p)\r\n", i, jobs[i].stack_addr, top);
    for (int k = 0; k < i; k++) {
      uint64 a = jobs[i].stack_addr, b = jobs[k].stack_addr;
      apart &= ((a > b ? a - b : b - a) >= STACK_SIZE);
    }
    for (int b = 0; b < 64; b++) heap_ok &= (jobs[i].heap_buf[b] == (uint8)(i * 16 + b));
  }
  check(args_ok, "each worker got its own argument");
  check(magic_ok, "workers read a global that main wrote (shared data)");
  check(heap_ok, "main reads what workers wrote into malloc memory (shared heap)");
  check(stacks_ok, "each worker used 96 KiB of its stack");
  check(region_ok, "each worker's stack is in the region for its id");
  check(apart, "worker stacks are at least one stack size apart");
  check((uint64)&main_local > STACK_TOP - STACK_SIZE, "main is still on the main stack");

  // The workers never yield, so three large counts mean the timer switched
  // between them. (Main is not compared: the stride scheduler lets a thread
  // that has run less, such as main after it blocked in printf, run alone
  // until it catches up, so workers can stand still while main spins.)
  uint64 lo = jobs[0].count, hi = jobs[0].count;
  for (int i = 0; i < NWORKERS; i++) {
    uint64 c = jobs[i].count;
    printf("threadtest: worker %d count %d\r\n", i, (int)c);
    if (c < lo) lo = c;
    if (c > hi) hi = c;
  }
  check(lo > 1000000, "every worker ran for a long time without yielding (preemption)");
  check(hi < 4 * lo, "workers got similar shares of the CPU");

  // sbrk from main is visible to the workers: memory above the old break
  uint8* fresh = sbrk(2 * PAGE);
  check(fresh != SBRK_FAILED, "sbrk works with several threads");
  if (fresh != SBRK_FAILED) {
    for (int i = 0; i < NWORKERS; i++) jobs[i].heap_buf = fresh + i * 64;  // workers are done with it
    fresh[0] = 1;
    check(fresh[0] == 1, "new heap page is usable");
  }

  // --- thread_exit ---
  int short_tid = thread_create(short_worker, (void*)77);
  check(short_tid > 0, "thread_create for a thread that will exit");
  check(wait_for(&short_ran), "the short thread ran");
  for (volatile uint64 spin = 0; spin < 20000000UL; spin++) {}  // let it reach thread_exit
  check(short_ran == 77, "code after thread_exit did not run");
  printf("threadtest: exited thread %d is %s\r\n", short_tid, state_of(short_tid));
  check(str_eq(state_of(short_tid), "ZOMBIE"), "an exited thread is a zombie until it is joined");
  check(write(STDOUT, "", 0) == 0, "standard output still works after a thread exit");
  check(jobs[0].arg_seen == &jobs[0] && shared_magic == MAGIC, "process memory is intact after a thread exit");

  // --- thread_join ---
  check(thread_join(short_tid) == 0, "join of a thread that already ended returns 0");
  check(str_eq(state_of(short_tid), "?"), "a joined thread is gone from the process table");
  check(thread_join(short_tid) == -1, "a second join of the same thread returns -1");
  check(thread_join(-1) == -1 && thread_join(1000) == -1, "join of an id out of range returns -1");
  int other = -1;  // a slot that belongs to another process
  {
    static struct proc_info infos[32];
    int n = process_info(infos, 32);
    for (int i = 0; i < n; i++)
      if (infos[i].pid == my_pid) other = infos[i].parent_pid;  // the shell
  }
  printf("threadtest: pid %d belongs to another process\r\n", other);
  check(other >= 0 && other != my_pid && thread_join(other) == -1, "join of another process returns -1");

  int slow_tid = thread_create(slow_worker, (void*)60000000UL);
  int was_done = (int)slow_done;
  check(slow_tid > 0 && thread_join(slow_tid) == 0, "join of a running thread returns 0");
  printf("threadtest: slow thread done before join: %d, after: %d\r\n", was_done, (int)slow_done);
  check(slow_done == 1, "join returned only after the thread ended (it blocked)");

  // two threads at once, joined in the opposite order of their end
  int late = thread_create(slow_worker, (void*)80000000UL);
  int early = thread_create(slow_worker, (void*)1000UL);
  check(thread_join(late) == 0 && thread_join(early) == 0 && slow_done == 3, "two joins, the later thread first");

  // more threads than the table holds, one after the other: join must free the slot
  int cycles = 0;
  for (int i = 1; i <= 40; i++) {
    int t = thread_create(quick_worker, (void*)(uint64)i);
    if (t <= 0 || thread_join(t) != 0) break;
    cycles++;
  }
  printf("threadtest: %d create and join cycles, sum %d\r\n", cycles, (int)quick_sum);
  check(cycles == 40 && quick_sum == 820, "40 create and join cycles (join frees the slot and the stack region)");

  // fill the process table: thread_create must fail cleanly
  int extra = 0;
  while (extra < 32 && thread_create(idler, nullptr) > 0) extra++;
  printf("threadtest: created %d more threads before failure\r\n", extra);
  check(extra > 0 && extra < 16, "thread_create returns -1 when the table is full");
  check(thread_create(idler, nullptr) == -1, "it still returns -1 on the next call");
  for (volatile uint64 spin = 0; spin < 50000000UL; spin++) {}
  check(idlers_started > 0, "the extra threads ran");

  printf("THREADTEST DONE: %d failed\r\n", failed);
  return 0;  // workers and idlers are still alive: see the comment at the top
}
