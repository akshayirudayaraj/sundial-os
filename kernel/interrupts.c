#include "interrupts.h"

#include "console.h"
#include "proc.h"
#include "scheduling.h"
#include "types.h"
#include "utils.h"
#include "aarch64.h"
#include "drivers/timer.h"
#include "drivers/uart.h"
#include "printf.h"
#include "context.h"
#include "syscall.h"
#include "vm/fault.h"

void handle_exception(void) {
  uint64 exception_syndrome;
  __asm__ volatile("mrs %0, ESR_EL1" : "=r"(exception_syndrome));

  uintptr_t exception_class = (exception_syndrome >> ESR_EL1_EC_OFFSET) & ESR_EL1_EC_MASK;

  uint64 exception_link;
  __asm__ volatile("mrs %0, ELR_EL1" : "=r"(exception_link));

  uint64 faulting_data_addr;
  __asm__ volatile("mrs %0, FAR_EL1" : "=r"(faulting_data_addr));

  struct fault f;
  if (fault_decode(exception_syndrome, exception_link, &f)) {
    printf("[kernel] page fault in kernel: ");
    fault_print(&f);
    panic("Page fault in EL1");
  }

  panic("Synchronous exception in EL1 or higher has exception syndrome register 0x%lx with "
          "exception class 0x%lx. Exception link register is 0x%lx and faulting data address is 0x%lx.", 
          exception_syndrome, exception_class, exception_link, faulting_data_addr);
}

static const char* exception_class_name(uint64 ec) {
  switch (ec) {
    case 0x00: return "undefined instruction";
    case 0x01: return "trapped WFI/WFE";
    case 0x07: return "trapped SIMD/FP access";
    case 0x0e: return "illegal execution state";
    case 0x15: return "svc instruction";
    case 0x18: return "trapped system register access";
    case 0x20: return "instruction abort from EL0";
    case 0x21: return "instruction abort from EL1";
    case 0x22: return "PC alignment fault";
    case 0x24: return "data abort from EL0";
    case 0x25: return "data abort from EL1";
    case 0x26: return "SP alignment fault";
    case 0x2f: return "SError";
    case 0x3c: return "brk instruction";
    default:   return "unknown";
  }
}

void handle_el0_sync(context_t* ctx) {
  uint64 exception_syndrome;
  __asm__ volatile("mrs %0, ESR_EL1" : "=r"(exception_syndrome));

  uintptr_t exception_class = (exception_syndrome >> ESR_EL1_EC_OFFSET) & ESR_EL1_EC_MASK;

  uint64 exception_link;
  __asm__ volatile("mrs %0, ELR_EL1" : "=r"(exception_link));

  uint64 faulting_data_addr;
  __asm__ volatile("mrs %0, FAR_EL1" : "=r"(faulting_data_addr));

  struct fault f;
  if (fault_decode(exception_syndrome, exception_link, &f)) {
    printf("[kernel] killed pid %d (%s): ", cur_proc->pid, cur_proc->shared_state->name);
    fault_print(&f);

    kill_cur_proc(cur_proc->shared_state->parent_pid == -1 ? false : true, -1);
  } else if (exception_class == ESR_EL1_EC_SVC_CAUSE) {
    uint64 syscall_number = exception_syndrome & (ESR_EL1_IMM_MASK);
    handle_syscall(ctx, syscall_number);
  } else {
    printf("[kernel] killed pid %d (%s): EC 0x%02lx (%s), ELR 0x%lx",
            cur_proc->pid, cur_proc->shared_state->name, exception_class,
            exception_class_name(exception_class), exception_link);
    if (exception_class >= 0x20 && exception_class <= 0x25) {
      printf(", FAR 0x%lx", faulting_data_addr);
    }
    printf("\r\n");

    kill_cur_proc(cur_proc->shared_state->parent_pid == -1 ? false : true, -1);
  }
}

void enable_interrupt_controller(void) {
  // Enable the ARM generic timer for core 0 by setting bit 1 of
  // the CORE0_TIMER_IRQ_CTRL register.
  mmio_write32(CORE0_TIMER_IRQ_CTRL, (0b1 << 1));

  // enable IRQs from the UART (which is at IRQ 57, which is bit 25 of bank 2)
  mmio_write32(ENABLE_IRQS_2, (0b1 << IRQ_57_UART_BANK_2_OFFSET));
}

void handle_interrupt(context_t* trapframe) {
  cur_proc->saved_ctx = trapframe;

  uint32 core0_interrupt_source = mmio_read32(CORE0_INTERRUPT_SOURCE);

  if ((core0_interrupt_source & (0b1 << 1)) != 0) { // if timer interrupt bit is set
    timer_interrupt(); 
    restore_context(trapframe);
  } else if ((core0_interrupt_source & (0b1 << 8)) != 0) { // if peripheral IRQ is pending
    uint32 irq_pending_source = mmio_read32(IRQ_PENDING_2);

    if (irq_pending_source & (0b1 << IRQ_57_UART_BANK_2_OFFSET)) {
      uart_interrupt();
      restore_context(trapframe);
    } else {
      panic("Unexpected peripheral IRQ");
    }
  } else {
    panic("Unexpected interrupt");
  }
}

// Unmask IRQs (clear PSTATE.I).
void enable_interrupts(void) {
  __asm__ volatile("msr DAIFCLR, #2" : : : "memory");
}

// Mask IRQs (set PSTATE.I) and return the previous DAIF value, so the caller
// can put back whatever state it had before with restore_interrupts().
unsigned long disable_interrupts(void) {
  unsigned long flags;
  __asm__ volatile("mrs %0, DAIF" : "=r"(flags) : : "memory");
  __asm__ volatile("msr DAIFSET, #2" : : : "memory");
  return flags;
}

// Write back a DAIF value returned by disable_interrupts().
void restore_interrupts(unsigned long flags) {
  __asm__ volatile("msr DAIF, %0" : : "r"(flags) : "memory");
}
