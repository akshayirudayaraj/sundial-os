#ifndef _DRIVERS_UART_H
#define _DRIVERS_UART_H

#include "memlayout.h"
#include "types.h"

// PL011 UART (p. 175ff, §13 of the BCM2835 ARM Peripherals datasheet; note
// errata)
#define UART_BASE (PERIPHERALS_BASE + 0x201000)
#define UART_DR (UART_BASE + 0x0)     // data register
#define UART_FR (UART_BASE + 0x18)    // flag register
#define UART_IBRD (UART_BASE + 0x24)  // baud-rate divisor register (integer)
#define UART_FBRD (UART_BASE + 0x28)  // baud-rate divisor register (fractional)
#define UART_LCRH (UART_BASE + 0x2c)  // line control register
#define UART_CR (UART_BASE + 0x30)    // control register

#define UART_IFLS (UART_BASE + 0x34)  // Interupt FIFO Level Select Register

// for the below three: RXI bit 4, RTI bit 6
#define UART_IMSC (UART_BASE + 0x38)  // Interupt Mask Set Clear Register
#define UART_MIS (UART_BASE + 0x40)   // Masked Interupt Status Register
#define UART_ICR (UART_BASE + 0x44)   // Interupt Clear Register

void uart_init();

void uart_send(char c);

void uart_send_string(const char* s);

void uart_interrupt(void);

#endif  // _DRIVERS_UART_H
