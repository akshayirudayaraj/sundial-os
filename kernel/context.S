#include "constant.h"
#include "aarch64.h"

// Save/restore context (ARMv8-A AArch64)

.global save_context
.global restore_context
.global yield_entry

// void yield_entry(void)f
yield_entry:
    msr  DAIFSET, #2            // 1. mask IRQs: the kernel runs uninterruptibly
    msr  ELR_EL1, x30           // 2. resume address = our return address
    mov  x9, #SPSR_KERNEL         // 3. processor state to resume the process with
    msr  SPSR_EL1, x9           //    (uses x9 as a scratch register; see below)
    sub  sp, sp, #S_FRAME_SIZE  // 4. make room for the context on the stack
    stp  fp, lr, [sp]           // 5. save fp/lr now: `bl` is about to clobber lr
    bl   save_context           // 6. save everything else
    mov  x0, sp                 // 7. arg0 = pointer to the saved context
    bl   handle_yield           //    ...and into C, never to return
    b    .                      //    (should be unreachable)

save_context:
  # save general purpose registers
  stp x0, x1, [sp, #16*1]
  stp x2, x3, [sp, #16*2]
  stp x4, x5, [sp, #16*3]
  stp x6, x7, [sp, #16*4]
  stp x8, x9, [sp, #16*5]
  stp x10, x11, [sp, #16*6]
  stp x12, x13, [sp, #16*7]
  stp x14, x15, [sp, #16*8]
  stp x16, x17, [sp, #16*9]
  stp x18, x19, [sp, #16*10]
  stp x20, x21, [sp, #16*11]
  stp x22, x23, [sp, #16*12]
  stp x24, x25, [sp, #16*13]
  stp x26, x27, [sp, #16*14]
  str x28, [sp, #16*15] 
  # 248 bytes in

  # x0, x1 already saved so free to override
  mrs x0, ELR_EL1
  mrs x1, SPSR_EL1
  stp x0, x1, [sp, #16*15+8]
  
  mrs x0, SP_EL0
  str x0, [sp, #16*16+8]
  # 272 bytes in

  mrs x0, FPCR
  str x0, [sp, #16*17]

  mrs x0, FPSR
  str x0, [sp, #16*17+8]

  # save floating point registers
  stp q0, q1, [sp, #32*9]
  stp q2, q3, [sp, #32*10]
  stp q4, q5, [sp, #32*11]
  stp q6, q7, [sp, #32*12]
  stp q8, q9, [sp, #32*13]
  stp q10, q11, [sp, #32*14]
  stp q12, q13, [sp, #32*15]
  stp q14, q15, [sp, #32*16]
  stp q16, q17, [sp, #32*17]
  stp q18, q19, [sp, #32*18]
  stp q20, q21, [sp, #32*19]
  stp q22, q23, [sp, #32*20]
  stp q24, q25, [sp, #32*21]
  stp q26, q27, [sp, #32*22]
  stp q28, q29, [sp, #32*23]
  stp q30, q31, [sp, #32*24]

  ret

restore_context:
  # x0 contains the address of the saved context
  # write saved SPSR_EL1, ELR_EL1, SP_EL0 back into sys registers
  ldr x9, [x0, #16*15+8]
  msr ELR_EL1, x9

  ldr x9, [x0, #16*16]
  msr SPSR_EL1, x9

  ldr x9, [x0, #16*16+8]
  msr SP_EL0, x9

  ldr x9, [x0, #16*17]
  msr FPCR, x9 

  ldr x9, [x0, #16*17+8]
  msr FPSR, x9 

  # restore x2-x30
  ldp x29, x30, [x0, #0]
  ldp x2, x3, [x0, #16*2]
  ldp x4, x5, [x0, #16*3]
  ldp x6, x7, [x0, #16*4]
  ldp x8, x9, [x0, #16*5]
  ldp x10, x11, [x0, #16*6]
  ldp x12, x13, [x0, #16*7]
  ldp x14, x15, [x0, #16*8]
  ldp x16, x17, [x0, #16*9]
  ldp x18, x19, [x0, #16*10]
  ldp x20, x21, [x0, #16*11]
  ldp x22, x23, [x0, #16*12]
  ldp x24, x25, [x0, #16*13]
  ldp x26, x27, [x0, #16*14]
  ldr x28, [x0, #16*15] 

  # restore floating point registers
  ldp q0, q1, [x0, #32*9]
  ldp q2, q3, [x0, #32*10]
  ldp q4, q5, [x0, #32*11]
  ldp q6, q7, [x0, #32*12]
  ldp q8, q9, [x0, #32*13]
  ldp q10, q11, [x0, #32*14]
  ldp q12, q13, [x0, #32*15]
  ldp q14, q15, [x0, #32*16]
  ldp q16, q17, [x0, #32*17]
  ldp q18, q19, [x0, #32*18]
  ldp q20, q21, [x0, #32*19]
  ldp q22, q23, [x0, #32*20]
  ldp q24, q25, [x0, #32*21]
  ldp q26, q27, [x0, #32*22]
  ldp q28, q29, [x0, #32*23]
  ldp q30, q31, [x0, #32*24]

  # reset stack pointer
  add sp, x0, #S_FRAME_SIZE

  # restore x0-x1 (x0 done last since it contained pointer to context start)
  ldp x0, x1, [x0, #16*1]

  // msr DAIFCLR, #2 // enable interrupts

  eret