#include "printf.h"

#include "drivers/uart.h"
#include "interrupts.h"
#include "types.h"

// Longest thing we ever render into a scratch buffer: a 64-bit value in
// decimal is 20 digits, plus a sign. Hex is at most 16 digits.
#define NUMBUF_LEN 24

// Size of the per-call output buffer. A longer message is sent in several
// chunks, and each chunk is atomic on its own.
#define OUTBUF_LEN 256

// Formatted output waiting to go to the UART. It lives on the stack of the
// caller of vprintf, so concurrent callers never share it.
struct outbuf {
  char data[OUTBUF_LEN];
  int len;
};

// Send the buffered characters to the UART with IRQs masked, so a timer
// interrupt cannot switch processes and interleave output mid-chunk.
static void flush(struct outbuf* out) {
  unsigned long flags = disable_interrupts();
  for (int i = 0; i < out->len; i++) uart_send(out->data[i]);
  restore_interrupts(flags);
  out->len = 0;
}

// Emit one character into the buffer and count it.
static int emit_char(struct outbuf* out, char c) {
  if (out->len == OUTBUF_LEN) flush(out);
  out->data[out->len++] = c;
  return 1;
}

// Emit a NUL-terminated string and count it.
static int emit_str(struct outbuf* out, const char* s) {
  int n = 0;
  while (*s != '\0') {
    n += emit_char(out, *s);
    s++;
  }
  return n;
}

// Report a caller error (bad format string) on the UART. This is the only
// error channel we have in a freestanding kernel.
static int emit_error(struct outbuf* out, const char* what, char spec) {
  int n = 0;
  n += emit_str(out, "<printf error: ");
  n += emit_str(out, what);
  if (spec != '\0') {
    n += emit_str(out, " '%");
    n += emit_char(out, spec);
    n += emit_char(out, '\'');
  }
  n += emit_char(out, '>');
  return n;
}

// Render the unsigned value `v` in the given base (10 or 16) into `buf`,
// writing digits from the END of the buffer backwards so we don't need to
// reverse them. Returns a pointer to the first digit. `buf` must have room
// for NUMBUF_LEN bytes; the result is NOT NUL-terminated, so the caller
// uses the returned length.
static const char* render_unsigned(uint64 v, unsigned base, char* buf,
                                   int* len) {
  static const char digits[] = "0123456789abcdef";
  char* p = buf + NUMBUF_LEN;
  int n = 0;
  do {
    p--;
    *p = digits[v % base];
    v /= base;
    n++;
  } while (v != 0);
  *len = n;
  return p;
}

// Emit `count` spaces.
static int emit_spaces(struct outbuf* out, int count) {
  int n = 0;
  for (int i = 0; i < count; i++) n += emit_char(out, ' ');
  return n;
}

// Emit a string padded with spaces to at least `width` characters, on the
// right if `left_align` is set and on the left otherwise.
static int emit_padded_str(struct outbuf* out, const char* s, int width,
                           bool left_align) {
  int len = 0;
  while (s[len] != '\0') len++;
  int pad = width > len ? width - len : 0;
  int n = 0;
  if (!left_align) n += emit_spaces(out, pad);
  n += emit_str(out, s);
  if (left_align) n += emit_spaces(out, pad);
  return n;
}

// Emit a number with optional sign, minimum width, and zero/space padding.
// Zero padding goes between the sign and the digits ("-0042"); space padding
// goes in front of the sign ("  -42"), or after the digits when left-aligned
// ("-42  "), matching the C library. Left alignment overrides zero padding.
static int emit_number(struct outbuf* out, uint64 magnitude, unsigned base,
                       bool negative, int width, bool zero_pad,
                       bool left_align) {
  char buf[NUMBUF_LEN];
  int ndigits;
  const char* digits = render_unsigned(magnitude, base, buf, &ndigits);

  int body_len = ndigits + (negative ? 1 : 0);
  int pad = width > body_len ? width - body_len : 0;
  int n = 0;

  if (left_align) zero_pad = false;
  if (!zero_pad && !left_align) n += emit_spaces(out, pad);
  if (negative) n += emit_char(out, '-');
  if (zero_pad) {
    for (int i = 0; i < pad; i++) n += emit_char(out, '0');
  }
  for (int i = 0; i < ndigits; i++) n += emit_char(out, digits[i]);
  if (left_align) n += emit_spaces(out, pad);
  return n;
}

// Split a signed value into (magnitude, sign) without overflowing on the
// most negative value: -(v + 1) is always representable, then add 1 back
// as an unsigned.
static uint64 signed_magnitude(int64 v, bool* negative) {
  if (v < 0) {
    *negative = true;
    return (uint64)(-(v + 1)) + 1;
  }
  *negative = false;
  return (uint64)v;
}

void vprintf(const char* fmt, va_list ap) {
  // Only len needs initializing: data is written before it is read.
  struct outbuf buf;
  buf.len = 0;
  struct outbuf* out = &buf;

  if (fmt == 0) {
    emit_error(out, "NULL format string", '\0');
    flush(out);
    return;
  }

  int n = 0;  // characters emitted so far; kept for debugging, not returned

  while (*fmt != '\0') {
    if (*fmt != '%') {
      n += emit_char(out, *fmt);
      fmt++;
      continue;
    }

    // We're at a '%'. Parse: %[-0][width][l]spec, flags in any order.
    fmt++;

    bool zero_pad = false;
    bool left_align = false;
    while (*fmt == '0' || *fmt == '-') {
      if (*fmt == '0') zero_pad = true;
      else left_align = true;
      fmt++;
    }

    int width = 0;
    while (*fmt >= '0' && *fmt <= '9') {
      width = width * 10 + (*fmt - '0');
      fmt++;
    }

    bool is_long = false;
    if (*fmt == 'l') {
      is_long = true;
      fmt++;
    }

    char spec = *fmt;
    if (spec == '\0') {
      n += emit_error(out, "format string ends after '%'", '\0');
      break;
    }
    fmt++;

    switch (spec) {
      case 'd': {
        int64 v = is_long ? va_arg(ap, long) : (int64)va_arg(ap, int);
        bool negative;
        uint64 mag = signed_magnitude(v, &negative);
        n += emit_number(out, mag, 10, negative, width, zero_pad, left_align);
        break;
      }
      case 'u': {
        uint64 v = is_long ? va_arg(ap, unsigned long)
                           : (uint64)va_arg(ap, unsigned int);
        n += emit_number(out, v, 10, false, width, zero_pad, left_align);
        break;
      }
      case 'x': {
        uint64 v = is_long ? va_arg(ap, unsigned long)
                           : (uint64)va_arg(ap, unsigned int);
        n += emit_number(out, v, 16, false, width, zero_pad, left_align);
        break;
      }
      case 'p': {
        // Pointers are 64 bits on AArch64: always print 0x + 16 hex digits
        // so addresses line up in output. A width beyond those 18 chars pads
        // with spaces like any other field.
        uintptr_t v = (uintptr_t)va_arg(ap, void*);
        int pad = width > 18 ? width - 18 : 0;
        if (!left_align) n += emit_spaces(out, pad);
        n += emit_str(out, "0x");
        n += emit_number(out, v, 16, false, 16, true, false);
        if (left_align) n += emit_spaces(out, pad);
        break;
      }
      case 'c': {
        // char is promoted to int when passed through '...'.
        char str[2] = {(char)va_arg(ap, int), '\0'};
        n += emit_padded_str(out, str, width, left_align);
        break;
      }
      case 's': {
        const char* s = va_arg(ap, const char*);
        n += emit_padded_str(out, s != 0 ? s : "(null)", width, left_align);
        break;
      }
      case '%': {
        n += emit_char(out, '%');
        break;
      }
      default: {
        n += emit_error(out, "unknown format specifier", spec);
        break;
      }
    }
  }

  flush(out);
  (void)n;
}

void printf(const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vprintf(fmt, ap);
  va_end(ap);
}
