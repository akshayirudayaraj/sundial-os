#ifndef _CONTEXT_H
#define _CONTEXT_H

#include "proc.h"

void yield_entry(void);

[[noreturn]] void restore_context(context_t* ctx);

#endif // _CONTEXT_H