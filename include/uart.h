/* Interrupt-driven UART0 driver (Stellaris LM3S6965; same PL011-derived
 * block and base address 0x4000C000 as the TM4C123 LaunchPad's UART0). */
#ifndef NANO_RTOS_UART_H
#define NANO_RTOS_UART_H

#include <stdint.h>

typedef struct {
    uint32_t rx_irqs, tx_irqs;   /* interrupts serviced, per direction */
    uint32_t rx_bytes, tx_bytes;
    uint32_t rx_drops;           /* software ring full: byte discarded */
} uart_stats_t;

extern volatile uart_stats_t uart_stats;

void uart_init(void);
void uart_putc(char c);          /* blocks (sleeps) while the TX ring is full */
void uart_putc_poll(char c);     /* busy-wait, no interrupts: panic/boot path */
void uart_write(const char *s);
void uart_flush(void);           /* thread only: sleep until TX has drained */
uint8_t uart_getc(void);         /* blocks on a semaphore until a byte arrives */

#endif
