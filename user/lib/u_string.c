#include "u_string.h"

size_t strlen(const char* s) {
  size_t n = 0;
  while (s[n] != '\0') n++;
  return n;
}

int strcmp(const char* a, const char* b) {
  while (*a != '\0' && *a == *b) {
    a++;
    b++;
  }
  return (unsigned char)*a - (unsigned char)*b;
}

int strncmp(const char* a, const char* b, size_t n) {
  for (size_t i = 0; i < n; i++) {
    if (a[i] != b[i] || a[i] == '\0') {
      return (unsigned char)a[i] - (unsigned char)b[i];
    }
  }
  return 0;
}

void* memcpy(void* dst, const void* src, size_t n) {
  uint8* d = dst;
  const uint8* s = src;

  // Same approach as the kernel's memcpy (kernel/utils.c): words only when
  // both pointers share alignment mod 8, four words per trip.
  if (((uintptr_t)d & 7) == ((uintptr_t)s & 7)) {
    while (n > 0 && ((uintptr_t)d & 7) != 0) {
      *d++ = *s++;
      n--;
    }

    uint64* dw = (uint64*)d;
    const uint64* sw = (const uint64*)s;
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

  while (n > 0) {
    *d++ = *s++;
    n--;
  }
  return dst;
}

// The formatting code below is adapted from kernel/printf.c: the same
// parser and number rendering, but writing into a caller's buffer instead
// of the UART.

// Longest thing we ever render into a scratch buffer: a 64-bit value in
// decimal is 20 digits, plus a sign. Hex is at most 16 digits.
#define NUMBUF_LEN 24

// Where formatted output goes. Characters past `size - 1` are counted but
// dropped, so the buffer always has room for the terminating NUL.
struct outbuf {
  char* data;
  size_t size;
  size_t len;  // characters produced so far, including dropped ones
};

static void emit_char(struct outbuf* out, char c) {
  if (out->len + 1 < out->size) out->data[out->len] = c;
  out->len++;
}

static void emit_str(struct outbuf* out, const char* s) {
  while (*s != '\0') {
    emit_char(out, *s);
    s++;
  }
}

static void emit_spaces(struct outbuf* out, int count) {
  for (int i = 0; i < count; i++) emit_char(out, ' ');
}

static void emit_error(struct outbuf* out, const char* what, char spec) {
  emit_str(out, "<sprintf error: ");
  emit_str(out, what);
  if (spec != '\0') {
    emit_str(out, " '%");
    emit_char(out, spec);
    emit_char(out, '\'');
  }
  emit_char(out, '>');
}

// Render `v` in base 10 or 16 into the END of `buf`; return a pointer to the
// first digit and store the digit count in `*len`. Not NUL-terminated.
static const char* render_unsigned(uint64 v, unsigned base, char* buf, int* len) {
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

static void emit_padded_str(struct outbuf* out, const char* s, int width, bool left_align) {
  int len = (int)strlen(s);
  int pad = width > len ? width - len : 0;
  if (!left_align) emit_spaces(out, pad);
  emit_str(out, s);
  if (left_align) emit_spaces(out, pad);
}

// Zero padding goes between the sign and the digits ("-0042"); space
// padding goes in front of the sign ("  -42"), or after the digits when
// left-aligned ("-42  "). Left alignment overrides zero padding.
static void emit_number(struct outbuf* out, uint64 magnitude, unsigned base, bool negative,
                        int width, bool zero_pad, bool left_align) {
  char buf[NUMBUF_LEN];
  int ndigits;
  const char* digits = render_unsigned(magnitude, base, buf, &ndigits);

  int body_len = ndigits + (negative ? 1 : 0);
  int pad = width > body_len ? width - body_len : 0;

  if (left_align) zero_pad = false;
  if (!zero_pad && !left_align) emit_spaces(out, pad);
  if (negative) emit_char(out, '-');
  if (zero_pad) {
    for (int i = 0; i < pad; i++) emit_char(out, '0');
  }
  for (int i = 0; i < ndigits; i++) emit_char(out, digits[i]);
  if (left_align) emit_spaces(out, pad);
}

// Split a signed value into (magnitude, sign) without overflowing on the
// most negative value.
static uint64 signed_magnitude(int64 v, bool* negative) {
  if (v < 0) {
    *negative = true;
    return (uint64)(-(v + 1)) + 1;
  }
  *negative = false;
  return (uint64)v;
}

int vsnprintf(char* buf, size_t size, const char* fmt, va_list ap) {
  struct outbuf o = {buf, size, 0};
  struct outbuf* out = &o;

  if (fmt == 0) {
    emit_error(out, "NULL format string", '\0');
    fmt = "";
  }

  while (*fmt != '\0') {
    if (*fmt != '%') {
      emit_char(out, *fmt);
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
      emit_error(out, "format string ends after '%'", '\0');
      break;
    }
    fmt++;

    switch (spec) {
      case 'd': {
        int64 v = is_long ? va_arg(ap, long) : (int64)va_arg(ap, int);
        bool negative;
        uint64 mag = signed_magnitude(v, &negative);
        emit_number(out, mag, 10, negative, width, zero_pad, left_align);
        break;
      }
      case 'u': {
        uint64 v = is_long ? va_arg(ap, unsigned long) : (uint64)va_arg(ap, unsigned int);
        emit_number(out, v, 10, false, width, zero_pad, left_align);
        break;
      }
      case 'x': {
        uint64 v = is_long ? va_arg(ap, unsigned long) : (uint64)va_arg(ap, unsigned int);
        emit_number(out, v, 16, false, width, zero_pad, left_align);
        break;
      }
      case 'p': {
        uintptr_t v = (uintptr_t)va_arg(ap, void*);
        int pad = width > 18 ? width - 18 : 0;
        if (!left_align) emit_spaces(out, pad);
        emit_str(out, "0x");
        emit_number(out, v, 16, false, 16, true, false);
        if (left_align) emit_spaces(out, pad);
        break;
      }
      case 'c': {
        // char is promoted to int when passed through '...'.
        char str[2] = {(char)va_arg(ap, int), '\0'};
        emit_padded_str(out, str, width, left_align);
        break;
      }
      case 's': {
        const char* s = va_arg(ap, const char*);
        emit_padded_str(out, s != 0 ? s : "(null)", width, left_align);
        break;
      }
      case '%': {
        emit_char(out, '%');
        break;
      }
      default: {
        emit_error(out, "unknown format specifier", spec);
        break;
      }
    }
  }

  if (size > 0) buf[o.len < size ? o.len : size - 1] = '\0';
  return (int)o.len;
}

int snprintf(char* buf, size_t size, const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(buf, size, fmt, ap);
  va_end(ap);
  return n;
}

int sprintf(char* buf, const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(buf, (size_t)-1, fmt, ap);
  va_end(ap);
  return n;
}
