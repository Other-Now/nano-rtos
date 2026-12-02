/* ARM semihosting SYS_EXIT: lets a QEMU test image report pass/fail as the
 * QEMU process exit status (0 = ApplicationExit, 1 = anything else).
 * On a real board without a debugger attached, BKPT would fault, so only test
 * and bench images call this outside the panic path. */
#ifndef NANO_RTOS_SEMIHOST_H
#define NANO_RTOS_SEMIHOST_H

#include <stdint.h>

static inline void __attribute__((noreturn)) semihost_exit(int ok)
{
    register uint32_t r0 __asm("r0") = 0x18u;                    /* SYS_EXIT */
    register uint32_t r1 __asm("r1") = ok ? 0x20026u : 0x20023u; /* ApplicationExit / RunTimeErrorUnknown */
    __asm volatile("bkpt 0xab" : : "r"(r0), "r"(r1) : "memory");
    for (;;) { }
}

#endif
