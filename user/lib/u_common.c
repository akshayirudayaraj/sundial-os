#include "u_common.h"

#include "u_types.h"
#include "u_string.h"

// longer output truncated
#define PRINTF_BUF_SIZE 512

// format into a local buffer, then hand the whole string to the kernel in one write() to stdout
void printf(const char* fmt, ...) {
  char buf[PRINTF_BUF_SIZE];

  va_list ap;
  va_start(ap, fmt);
  int len = vsnprintf(buf, sizeof(buf), fmt, ap);  // bounded: never overflows buf
  va_end(ap);

  if (len <= 0) return;

  uint64 n = (uint64) len < sizeof(buf) ? (uint64) len : sizeof(buf) - 1;
  write(1, buf, n);
}

char getc() {
  char c[1];
  read(STDIN, c, 1);
  return c[0];
}

int hasc() {
  return peek(STDIN);
}