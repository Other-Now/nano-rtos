/* Cortex-M3 port: inline primitives the portable kernel uses.
 *
 * Critical sections use BASEPRI, not PRIMASK. Raising BASEPRI to
 * PORT_KERNEL_BASEPRI masks only interrupts at that priority or lower
 * (numerically >= 0x40). Anything more urgent (0x00, 0x20) keeps running
 * while the kernel is inside a critical section, so the kernel adds zero
 * latency to it. Those "zero-latency" ISRs must not call the kernel.
 *
 * LM3S6965 / TM4C123 implement 3 priority bits: values are 0x00..0xE0 in
 * steps of 0x20.
 */
#ifndef NANO_RTOS_PORT_IMPL_H
#define NANO_RTOS_PORT_IMPL_H

#include <stdint.h>

#define PORT_KERNEL_BASEPRI 0x40u   /* keep in sync with context.S */
#define PORT_PRIO_UART      0x60u   /* kernel-aware */
#define PORT_PRIO_SYSTICK   0x80u   /* kernel-aware */
#define PORT_PRIO_PENDSV    0xE0u   /* lowest: switch only after all ISRs */

#define PORT_CPU_HZ   12000000u     /* LM3S6965 at reset (12 MHz crystal) */
#define K_TICK_HZ     1000u

#define SCB_ICSR       (*(volatile uint32_t *)0xE000ED04u)
#define ICSR_PENDSVSET (1u << 28)

/* Enter: remember the old mask, raise it with BASEPRI_MAX (which can only
 * raise, so it nests safely), then ISB so the new mask applies to the very
 * next instruction. */
static inline __attribute__((always_inline)) uint32_t port_crit_enter(void)
{
    uint32_t prev, v = PORT_KERNEL_BASEPRI;
    __asm volatile("mrs %0, basepri" : "=r"(prev));
    __asm volatile("msr basepri_max, %0\n\tisb" : : "r"(v) : "memory");
    return prev;
}

/* Exit: restore. The ISB matters for blocking calls. If this call pended
 * PendSV, the switch must happen before the next instruction; otherwise
 * k_sem_take could return to its caller without holding the token. */
static inline __attribute__((always_inline)) void port_crit_exit(uint32_t prev)
{
    __asm volatile("msr basepri, %0\n\tisb" : : "r"(prev) : "memory");
}

static inline __attribute__((always_inline)) void port_pend_switch(void)
{
    SCB_ICSR = ICSR_PENDSVSET;
}

static inline void port_idle(void)
{
    __asm volatile("wfi");
}

uint32_t *port_stack_init(uint32_t *top, void (*entry)(void *), void *arg,
                          void (*exit_fn)(void));
void port_tick_init(void);
void port_start_first(void) __attribute__((noreturn));
void port_panic(const char *why, const char *who) __attribute__((noreturn));

#endif
