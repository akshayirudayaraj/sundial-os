#include "constant.h"

.section .text                    // 1. put the table in the code segment
.globl exception_vector_table     // 2. make the exception vector table visible to C code
.balign 0x800                     // 3. align the table to a 2 KiB boundary, as hardware requires
exception_vector_table:           // 4. label that defines the actual table and its memory location
  // Current EL, using SP_EL0 (unused in our OS)
  .balign 0x80                  // ensure 128-byte alignment for next entry
  b .                           // 0x000: synchronous
  .balign 0x80                  // ensure 128-byte alignment for next entry
  b .                           // 0x080: IRQ
  .balign 0x80                  // ensure 128-byte alignment for next entry
  b .                           // 0x100: FIQ
  .balign 0x80                  // ensure 128-byte alignment for next entry
  b .                           // 0x180: SError

  // Current EL, using SP_ELx (x > 0)
  .balign 0x80                  // ensure 128-byte alignment for next entry
  b sync_exception_entry        // 0x200: synchronous
  .balign 0x80                  // ensure 128-byte alignment for next entry
  b async_exception_entry       // 0x280: IRQ
  .balign 0x80                  // ensure 128-byte alignment for next entry
  b .                           // 0x300: FIQ
  .balign 0x80                  // ensure 128-byte alignment for next entry
  b .                           // 0x380: SError

  // Lower EL, in AArch64
  .balign 0x80                  // ensure 128-byte alignment for next entry
  b sync_exception_entry_el0    // 0x400: synchronous
  .balign 0x80                  // ensure 128-byte alignment for next entry
  b async_exception_entry       // 0x480: IRQ
  .balign 0x80                  // ensure 128-byte alignment for next entry
  b .                           // 0x500: FIQ
  .balign 0x80                  // ensure 128-byte alignment for next entry
  b .                           // 0x580: SError

  // Lower EL, in AArch32
  .balign 0x80                  // ensure 128-byte alignment for next entry
  b .                           // 0x600: synchronous
  .balign 0x80                  // ensure 128-byte alignment for next entry
  b .                           // 0x680: IRQ
  .balign 0x80                  // ensure 128-byte alignment for next entry
  b .                           // 0x700: FIQ
  .balign 0x80                  // ensure 128-byte alignment for next entry
  b .                           // 0x780: SError

.global exception_init
exception_init:
  msr VBAR_EL1, x0
  ret

// .global sync_exception_entry
sync_exception_entry:  
  sub  sp, sp, #S_FRAME_SIZE  // make room for the context on the stack
  stp  fp, lr, [sp]           // save fp/lr now: `bl` is about to clobber lr
  bl   save_context           // save everything else
  mov  x0, sp                 // arg0 = pointer to the saved context

  bl handle_exception
  b .                      //    (should be unreachable)

sync_exception_entry_el0:
  sub  sp, sp, #S_FRAME_SIZE  // make room for the context on the stack
  stp  fp, lr, [sp]           // save fp/lr now: `bl` is about to clobber lr
  bl   save_context           // save everything else
  mov  x0, sp                 // arg0 = pointer to the saved context

  bl handle_el0_sync
  b .                      //    (should be unreachable)

async_exception_entry:  
  sub  sp, sp, #S_FRAME_SIZE  // make room for the context on the stack
  stp  fp, lr, [sp]           // save fp/lr now: `bl` is about to clobber lr
  bl   save_context           // save everything else
  mov  x0, sp                 // arg0 = pointer to the saved context

  bl handle_interrupt
  b .                      //    (should be unreachable)