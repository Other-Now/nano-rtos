/* Tiny printf: %s %c %d %u %x %% with optional zero-pad and width (%08x).
 * All integer arguments are 32-bit. */
#ifndef NANO_RTOS_KPRINTF_H
#define NANO_RTOS_KPRINTF_H

extern void (*k_putc)(char);
void k_printf(const char *fmt, ...);

#endif
