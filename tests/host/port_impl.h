/* Host stand-in for the Cortex-M3 port, so kernel/sched.c can be unit-tested
 * with gcc + sanitizers. A "context switch" is simulated by the test calling
 * host_switch(), which does what PendSV does to k_sched. */
#ifndef NANO_RTOS_PORT_IMPL_H
#define NANO_RTOS_PORT_IMPL_H

#include <stdint.h>

extern int host_crit_depth;
extern int host_pend_count;

static inline uint32_t port_crit_enter(void) { host_crit_depth++; return 0; }
static inline void port_crit_exit(uint32_t prev) { (void)prev; host_crit_depth--; }
static inline void port_pend_switch(void) { host_pend_count++; }
static inline void port_idle(void) { }

uint32_t *port_stack_init(uint32_t *top, void (*entry)(void *), void *arg,
                          void (*exit_fn)(void));
void port_tick_init(void);
void port_start_first(void);
void port_panic(const char *why, const char *who) __attribute__((noreturn));

#endif
