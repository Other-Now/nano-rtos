/* Cortex-M3 port, C half: initial stack frame, SysTick, priorities, faults. */
#include "kernel.h"
#include "port_impl.h"
#include "kprintf.h"
#include "semihost.h"
#include "uart.h"

#define SYST_CSR   (*(volatile uint32_t *)0xE000E010u)
#define SYST_RVR   (*(volatile uint32_t *)0xE000E014u)
#define SYST_CVR   (*(volatile uint32_t *)0xE000E018u)
#define SCB_SHPR2  (*(volatile uint32_t *)0xE000ED1Cu)
#define SCB_SHPR3  (*(volatile uint32_t *)0xE000ED20u)
#define SCB_CFSR   (*(volatile uint32_t *)0xE000ED28u)
#define SCB_HFSR   (*(volatile uint32_t *)0xE000ED2Cu)
#define SCB_MMFAR  (*(volatile uint32_t *)0xE000ED34u)
#define SCB_BFAR   (*(volatile uint32_t *)0xE000ED38u)

uint32_t *port_stack_init(uint32_t *top, void (*entry)(void *), void *arg,
                          void (*exit_fn)(void))
{
    /* AAPCS wants 8-byte alignment at public interfaces; exception entry
     * relies on it too (STKALIGN). */
    uint32_t *sp = (uint32_t *)((uintptr_t)top & ~(uintptr_t)7u);

    *--sp = 0x01000000u;                      /* xPSR: T bit set */
    *--sp = (uint32_t)entry & ~1u;            /* PC: bit 0 must be clear */
    *--sp = (uint32_t)exit_fn;                /* LR: task returns into exit */
    *--sp = 0x12121212u;                      /* R12 */
    *--sp = 0x03030303u;                      /* R3 */
    *--sp = 0x02020202u;                      /* R2 */
    *--sp = 0x01010101u;                      /* R1 */
    *--sp = (uint32_t)arg;                    /* R0: the task argument */
    for (uint32_t r = 11; r >= 4; r--)        /* R11 .. R4 (recognisable) */
        *--sp = 0x01010101u * r;
    return sp;
}

/* Called by k_start() just before the first task runs. */
void port_tick_init(void)
{
    /* SHPR2[31:24] = SVC, SHPR3[23:16] = PendSV, SHPR3[31:24] = SysTick */
    SCB_SHPR2 = (SCB_SHPR2 & 0x00FFFFFFu) | (0x00u << 24);
    SCB_SHPR3 = (SCB_SHPR3 & 0x0000FFFFu) | (PORT_PRIO_PENDSV << 16) |
                (PORT_PRIO_SYSTICK << 24);
    SYST_RVR = PORT_CPU_HZ / K_TICK_HZ - 1u;
    SYST_CVR = 0;
    SYST_CSR = 7u;                            /* CPU clock, interrupt, enable */
}

void SysTick_Handler(void)
{
    k_tick();
}

__attribute__((weak)) void app_panic_hook(const char *why, const char *who)
{
    (void)why;
    (void)who;
}

void port_panic(const char *why, const char *who)
{
    __asm volatile("cpsid i");
    k_putc = uart_putc_poll;                  /* no interrupts from here on */
    k_printf("\r\nPANIC: %s (%s)\r\n", why, who ? who : "?");
    app_panic_hook(why, who);
    semihost_exit(0);
}

void port_fault_report(uint32_t *frame)
{
    __asm volatile("cpsid i");
    k_putc = uart_putc_poll;
    k_printf("\r\nHARDFAULT pc=%08x lr=%08x xpsr=%08x\r\n",
             frame[6], frame[5], frame[7]);
    k_printf("  cfsr=%08x hfsr=%08x mmfar=%08x bfar=%08x task=%s\r\n",
             SCB_CFSR, SCB_HFSR, SCB_MMFAR, SCB_BFAR,
             k_sched.current ? k_sched.current->name : "-");
    app_panic_hook("hardfault", k_sched.current ? k_sched.current->name : "-");
    semihost_exit(0);
}
