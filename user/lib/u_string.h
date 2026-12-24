#ifndef _U_STRING_H
#define _U_STRING_H

#include "u_types.h"

size_t strlen(const char* s);
int strcmp(const char* a, const char* b);
int strncmp(const char* a, const char* b, size_t n);

// Copy n bytes from src to dst; the regions must not overlap. Returns dst.
// Copies 8 bytes at a time when dst and src share alignment mod 8.
void* memcpy(void* dst, const void* src, size_t n);

// Format into `buf` like the kernel's printf, writing at most `size` bytes
// including the terminating NUL. Returns the length the full output would
// have had (so a return value >= size means it was cut short).
//
// Supported conversion specifiers (the same set as the kernel's printf):
//   %d  %u    int / unsigned int
//   %ld %lu   long / unsigned long
//   %x  %lx   unsigned int / unsigned long, lowercase hexadecimal
//   %p        pointer, printed as 0x followed by 16 zero-padded hex digits
//   %c        single character
//   %s        NUL-terminated string (a NULL pointer prints "(null)")
//   %%        literal '%'
// with optional flags '-' (left-align) and '0' (zero-pad) and a minimum
// field width, e.g. "%08lx" or "%-10s". An unknown specifier is written
// into the output as "<sprintf error: ...>".
int vsnprintf(char* buf, size_t size, const char* fmt, va_list ap);
int snprintf(char* buf, size_t size, const char* fmt, ...);

// Like snprintf with no size limit. Only use it when the output is known
// to fit.
int sprintf(char* buf, const char* fmt, ...);

#endif  // _U_STRING_H
