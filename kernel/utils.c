#include "utils.h"

#include "printf.h"
#include "debug.h"

unsigned int delay_cycles(uint64 ctr) {
  while (ctr--) {
    __asm__ volatile("nop");
  }
  return ctr;
}

// Copy at most n - 1 characters of src into dst and always NUL-terminate.
void copy_str(char* dst, const char* src, int n) {
  int i = 0;
  if (src != nullptr) {
    for (; i < n - 1 && src[i] != '\0'; i++) dst[i] = src[i];
  }
  dst[i] = '\0';
}

void* memmove(void* dest, const void* src, uint64 n) {
  // We use 8-bit (1 byte) pointers to copy byte-by-byte.
  uint8* d = dest;
  const uint8* s = src;

  if (d == s || n == 0) {
    return dest;
  }

  if (d < s) {  // Copy forwards if destination before source
    for (uint64 i = 0; i < n; i++) {
      d[i] = s[i];
    }
  } else {
    // Source before destination, copy backwards to handle overlap
    for (uint64 i = n; i != 0; i--) {
      d[i - 1] = s[i - 1];
    }
  }

  return dest;
}

void* memcpy(void* dest, const void* src, uint64 n) {
  uint8* d = dest;
  const uint8* s = src;

  // Words can only be used when both pointers can reach 8-byte alignment
  // together; otherwise every 64-bit access on one side would be unaligned
  // (an alignment fault, exception class 0x25). Fall back to bytes then.
  if (((uintptr_t)d & 7) == ((uintptr_t)s & 7)) {
    // bytes until the destination (and so the source) is 8-byte aligned
    while (n > 0 && ((uintptr_t)d & 7) != 0) {
      *d++ = *s++;
      n--;
    }

    uint64* dw = (uint64*)d;
    const uint64* sw = (const uint64*)s;

    // four words per trip, then single words
    while (n >= 32) {
      dw[0] = sw[0];
      dw[1] = sw[1];
      dw[2] = sw[2];
      dw[3] = sw[3];
      dw += 4;
      sw += 4;
      n -= 32;
    }
    while (n >= 8) {
      *dw++ = *sw++;
      n -= 8;
    }

    d = (uint8*)dw;
    s = (const uint8*)sw;
  }

  // the remaining bytes (or all of them, if the alignments differ)
  while (n > 0) {
    *d++ = *s++;
    n--;
  }

  return dest;
}

// Compare memcpy against a byte-at-a-time copy for every source and
// destination alignment 0-15 and a spread of lengths, and check that the
// bytes just outside the destination are untouched. Panics on a mismatch.
void test_memcpy(void) {
  static uint8 src[1200];
  static uint8 dst[1200];
  static const uint64 lens[] = {0, 1, 7, 8, 9, 15, 16, 17, 31, 32, 33, 63, 64, 65, 255, 1000};

  for (int i = 0; i < (int)sizeof(src); i++) src[i] = (uint8)(i * 7 + 3);

  for (uint64 so = 0; so < 16; so++) {
    for (uint64 doff = 0; doff < 16; doff++) {
      for (uint64 li = 0; li < sizeof(lens) / sizeof(lens[0]); li++) {
        uint64 n = lens[li];
        memset(dst, 0xAA, sizeof(dst));

        void* ret = memcpy(dst + doff + 8, src + so, n);
        CHECK(ret == dst + doff + 8);

        for (uint64 k = 0; k < n; k++) {
          CHECK(dst[doff + 8 + k] == src[so + k]);
        }
        // guard bytes on both sides
        for (uint64 k = 0; k < doff + 8; k++) CHECK(dst[k] == 0xAA);
        for (uint64 k = doff + 8 + n; k < doff + 8 + n + 8; k++) CHECK(dst[k] == 0xAA);
      }
    }
  }
}

void* memset(void* src, int c, uint64 n) {
  char* s = src;

  for (uint64 i = 0; i < n; ++i) {
    s[i] = c;
  }

  return src;
}

void panic(const char* fmt, ...) {
  printf("\r\nKERNEL PANIC: ");

  // Forward our variable arguments to vprintf. `va_start` must be given the
  // last named parameter so it knows where the variadic ones begin on the
  // stack/in registers; `va_end` releases whatever `va_start` set up.
  va_list ap;
  va_start(ap, fmt);
  vprintf(fmt, ap);
  va_end(ap);

  printf("\r\n");

  // Halt. Mask all interrupts (DAIF: Debug, SError, IRQ, FIQ) so nothing
  // can wake us into handler code with the kernel in a broken state, then
  // spin. `wfe` (wait for event) parks the core in low power instead of
  // burning cycles; if it ever returns we just loop back into it.
  __asm__ volatile("msr daifset, #0xf");
  for (;;) {
    __asm__ volatile("wfe");
  }
}
