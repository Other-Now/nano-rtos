/* Interrupt-driven UART0 for Stellaris LM3S6965 (PL011-derived).
 *
 * RX: the ISR drains the data register into a 64-byte ring and gives one
 *     semaphore count per byte; uart_getc() sleeps on that semaphore, so a
 *     reader task uses no CPU while waiting.
 * TX: uart_putc() queues into a 256-byte ring. A "tx_space" semaphore counts
 *     free slots, so a writer sleeps when the ring is full instead of spinning.
 *     The TX interrupt only fires when the transmitter empties, so the first
 *     byte of a burst is written by hand ("priming") and the ISR sends the
 *     rest one interrupt per byte.
 *
 * FIFOs are disabled (LCRH.FEN = 0): one interrupt per byte, simple and
 * identical under QEMU and silicon. Enabling the 16-byte FIFOs plus the RX
 * timeout interrupt is the obvious throughput upgrade on real hardware.
 */
#include "uart.h"
#include "kernel.h"
#include "port_impl.h"
#include "ringbuf.h"

#define UART0_BASE 0x4000C000u
#define UREG(off)  (*(volatile uint32_t *)(UART0_BASE + (off)))
#define UART_DR    UREG(0x000)
#define UART_FR    UREG(0x018)
#define UART_IBRD  UREG(0x024)
#define UART_FBRD  UREG(0x028)
#define UART_LCRH  UREG(0x02C)
#define UART_CTL   UREG(0x030)
#define UART_IM    UREG(0x038)
#define UART_MIS   UREG(0x040)
#define UART_ICR   UREG(0x044)

#define FR_RXFE    (1u << 4)
#define FR_TXFF    (1u << 5)
#define INT_RX     (1u << 4)
#define INT_TX     (1u << 5)
#define INT_RT     (1u << 6)

/* System control and GPIO port A (UART0 is on PA0/PA1). */
#define SYSCTL_RCGC1 (*(volatile uint32_t *)0x400FE104u)
#define SYSCTL_RCGC2 (*(volatile uint32_t *)0x400FE108u)
#define GPIOA_AFSEL  (*(volatile uint32_t *)0x40004420u)
#define GPIOA_DEN    (*(volatile uint32_t *)0x4000451Cu)

#define NVIC_ISER0   (*(volatile uint32_t *)0xE000E100u)
#define NVIC_ISPR0   (*(volatile uint32_t *)0xE000E200u)
#define NVIC_IPR(n)  (*(volatile uint8_t *)(0xE000E400u + (n)))
#define IRQ_UART0    5u

#define RX_SIZE 64u
#define TX_SIZE 256u

volatile uart_stats_t uart_stats;

static uint8_t rx_mem[RX_SIZE], tx_mem[TX_SIZE];
static ringbuf_t rx, tx;
static k_sem_t rx_avail;          /* bytes waiting in rx */
static k_sem_t tx_space;          /* free slots in tx */
static volatile int tx_active;    /* a byte is in flight; the ISR owns TX */

void uart_init(void)
{
    SYSCTL_RCGC1 |= 1u;                     /* UART0 clock */
    SYSCTL_RCGC2 |= 1u;                     /* GPIOA clock */
    (void)SYSCTL_RCGC2;                     /* a few cycles before access */
    GPIOA_AFSEL |= 3u;
    GPIOA_DEN |= 3u;

    rb_init(&rx, rx_mem, RX_SIZE);
    rb_init(&tx, tx_mem, TX_SIZE);
    k_sem_init(&rx_avail, 0);
    k_sem_init(&tx_space, TX_SIZE);
    tx_active = 0;

    UART_CTL = 0;
    UART_IBRD = 6;                          /* 12 MHz / (16 * 115200) = 6.51 */
    UART_FBRD = 33;                         /* 0.51 * 64 + 0.5 */
    UART_LCRH = 3u << 5;                    /* 8N1, FIFOs off */
    UART_ICR = 0x7FFu;
    UART_IM = INT_RX | INT_RT;
    UART_CTL = (1u << 0) | (1u << 8) | (1u << 9);   /* UARTEN, TXE, RXE */

    NVIC_IPR(IRQ_UART0) = PORT_PRIO_UART;
    NVIC_ISER0 = 1u << IRQ_UART0;
    /* A byte may already be sitting in the receive register from before init
     * (the ICR write above just cleared its interrupt status). With FIFOs off
     * the RX interrupt fires only when a NEW byte arrives, so that byte would
     * never be read. Pend the IRQ once by hand; the ISR drains on RXFE. */
    NVIC_ISPR0 = 1u << IRQ_UART0;
}

void uart_putc_poll(char c)
{
    while (UART_FR & FR_TXFF) { }
    UART_DR = (uint8_t)c;
}

void uart_putc(char c)
{
    if (!k_sched.current) {                 /* scheduler not running yet */
        uart_putc_poll(c);
        return;
    }
    k_sem_take(&tx_space);                  /* sleep if the ring is full */

    int primed = 0;
    uint32_t s = port_crit_enter();         /* masks the UART ISR too */
    if (!tx_active) {
        tx_active = 1;                      /* prime: the first byte goes straight out */
        UART_DR = (uint8_t)c;
        UART_IM |= INT_TX;
        uart_stats.tx_bytes++;
        primed = 1;
    } else {
        rb_push(&tx, (uint8_t)c);           /* cannot fail: we hold a slot */
    }
    port_crit_exit(s);
    if (primed)
        k_sem_give(&tx_space);              /* that byte never used a slot */
}

void uart_write(const char *s)
{
    while (*s)
        uart_putc(*s++);
}

void uart_flush(void)
{
    while (tx_active && k_sched.current)
        k_sleep(1);
}

uint8_t uart_getc(void)
{
    uint8_t b = 0;
    k_sem_take(&rx_avail);
    uint32_t s = port_crit_enter();         /* allow several reader tasks */
    rb_pop(&rx, &b);
    port_crit_exit(s);
    return b;
}

void UART0_Handler(void)
{
    uint32_t mis = UART_MIS;
    UART_ICR = mis;

    /* Drain on the FR.RXFE level, not on MIS: the status bit is only a hint
     * and can be lost (see uart_init). */
    if (!(UART_FR & FR_RXFE)) {
        uart_stats.rx_irqs++;
        while (!(UART_FR & FR_RXFE)) {
            uint8_t b = (uint8_t)UART_DR;
            uart_stats.rx_bytes++;
            if (rb_push(&rx, b))
                k_sem_give(&rx_avail);
            else
                uart_stats.rx_drops++;
        }
    }

    if (mis & INT_TX) {
        uint8_t b;
        uart_stats.tx_irqs++;
        if (rb_pop(&tx, &b)) {
            UART_DR = b;
            uart_stats.tx_bytes++;
            k_sem_give(&tx_space);
        } else {
            tx_active = 0;                  /* ring drained; next putc primes */
            UART_IM &= ~INT_TX;
        }
    }
}
