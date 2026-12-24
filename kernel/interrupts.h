#ifndef _INTERRUPTS_H
#define _INTERRUPTS_H

#include "memlayout.h"
#include "proc.h"

// Add any necessary definitions here.
#define CORE0_TIMER_IRQ_CTRL (ARM_LOCAL_PERIPHERALS_BASE + 0x40)
#define CORE0_INTERRUPT_SOURCE (ARM_LOCAL_PERIPHERALS_BASE + 0x60)

// ARM interrupt register for BC2835 interrupt controller
#define ARM_INTERRUPT_REGISTER_BASE (PERIPHERALS_BASE + 0xB000)
#define IRQ_PENDING_2 (ARM_INTERRUPT_REGISTER_BASE + 0x208)
#define ENABLE_IRQS_2 (ARM_INTERRUPT_REGISTER_BASE + 0x214)
#define IRQ_57_UART_BANK_2_OFFSET 25

// Declare public functions like `handle_interrupt` and `enable_interrupts`
void handle_exception(void);
void handle_el0_sync(context_t* ctx) ;
void enable_interrupt_controller(void);

void handle_interrupt(context_t* trapframe);

// PSTATE.DAIF helpers for masking IRQs
void enable_interrupts(void);
unsigned long disable_interrupts(void);
void restore_interrupts(unsigned long flags);

#endif  // _INTERRUPTS_H
