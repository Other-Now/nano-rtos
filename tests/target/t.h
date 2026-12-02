/* Minimal on-target test harness: print a verdict, then end the QEMU process
 * through semihosting (exit status 0 = pass). Call only from task context. */
#ifndef NANO_RTOS_T_H
#define NANO_RTOS_T_H

#include "kernel.h"
#include "kprintf.h"
#include "semihost.h"
#include "uart.h"

#define T_ASSERT(c)                                                          \
    do {                                                                     \
        if (!(c)) {                                                          \
            uart_flush();                                                    \
            k_putc = uart_putc_poll;                                         \
            k_printf("FAIL %s:%d: %s\r\n", __FILE__, __LINE__, #c);          \
            semihost_exit(0);                                                \
        }                                                                    \
    } while (0)

static inline void t_pass(const char *name)
{
    uart_flush();
    k_putc = uart_putc_poll;
    k_printf("PASS %s\r\n", name);
    semihost_exit(1);
}

#define STACK(name, words) static uint32_t name[words] __attribute__((aligned(8)))

#endif
