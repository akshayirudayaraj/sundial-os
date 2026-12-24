#ifndef _PRINTF_H
#define _PRINTF_H

#include "types.h"

// Minimal printf for the kernel. Output goes to the PL011 UART via
// `uart_send`, one character at a time. No standard library is available.
//
// Supported conversion specifiers:
//   %d  %u    int / unsigned int
//   %ld %lu   long / unsigned long
//   %x  %lx   unsigned int / unsigned long, lowercase hexadecimal
//   %p        pointer, printed as 0x followed by 16 zero-padded hex digits
//   %c        single character
//   %s        NUL-terminated string (a NULL pointer prints "(null)")
//   %%        literal '%'
//
// An optional minimum field width may precede the specifier, e.g. "%8x".
// A leading '0' in the width pads with zeros instead of spaces, e.g. "%08lx".
// A leading '-' left-aligns the field (pads on the right), e.g. "%-10s";
// it overrides '0'. Width applies to every specifier except %%. For %p it
// only adds spaces once the width exceeds the fixed 18 characters.
//
// Anything else (an unknown specifier, or a '%' at the end of the format
// string) is a caller error. It is reported on the UART as
// "<printf error: ...>" and formatting continues past it. A NULL format
// string is reported the same way and produces no other output.
//
// Neither function returns a value: the user-space library calls vprintf
// through a `void (*)(const char*, va_list)` pointer, so the kernel's
// signature must match it exactly.

void printf(const char* fmt, ...);
void vprintf(const char* fmt, va_list ap);

#endif  // _PRINTF_H
