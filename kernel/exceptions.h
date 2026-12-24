#ifndef _EXCEPTIONS_H
#define _EXCEPTIONS_H

extern unsigned char exception_vector_table[];

void exception_init(void* table_addr);

#endif // _EXCEPTIONS_H