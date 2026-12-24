#include "uart.h"

#include "gpio.h"
#include "utils.h"
#include "printf.h"
#include "console.h"

void uart_init() {
  gpio_init();

  mmio_write32(UART_CR, 0); // disable UART
  
  // set baud rate
  mmio_write32(UART_IBRD, 26); 
  mmio_write32(UART_FBRD, 3);

  // set 8-bit word length and enable FIFO
  mmio_write32(UART_LCRH, (0b11 << 5) | (0b1 << 4)); 

  // enable UART with transmit, receive, and CTS flow control
  mmio_write32(UART_CR, (0b1 << 15) | (0b11 << 8) | (0b1)); 

  // unmask receive interrupts on the UART
  // unmasking RTIM too so that interrupts are triggered after nothing has come for a while
  // even if not at a configured send byte boundary
  mmio_write32(UART_IMSC, (0b1 << 4) | (0b1 << 6));
}

void uart_send(char c) {
  while (true) {
    bool transmit_fifo_full = (mmio_read32(UART_FR) >> 5) & 1;
    if (transmit_fifo_full) {
      continue;
    } else {
      mmio_write32(UART_DR, c);
      return;
    }
  }
}

void uart_send_string(const char* s) {
  while (*s != '\0') {
    uart_send(*s);
    s++;
  }
}

void uart_interrupt(void) {
  // acknowledge interrupt
  mmio_write32(UART_ICR, (0b1 << 4) | (0b1 << 6));

  // drain receive FIFO
  while (((mmio_read32(UART_FR) >> 4) & 1) != 1) { // while receive FIFO non-empty
    char c = (char) mmio_read32(UART_DR); // just getting the char from low 8 bits
    console_handle_input(c);
  }
}