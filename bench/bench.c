/* Benchmark image. It reports nothing itself: tools/cycles.py runs it under
 * QEMU with an instruction-level exec trace and measures the distance between
 * the marker functions below.
 *
 *   phase 1  yield ping-pong: two equal-priority tasks, k_yield() back and forth
 *   phase 2  semaphore wake:  low gives, high (blocked) preempts
 *   phase 3  UART RX:         byte arrives -> ISR -> blocked reader task runs
 *
 * Markers are empty non-inlined functions, so each is one BX LR the trace can
 * find by symbol. */
#include "kernel.h"
#include "kprintf.h"
#include "semihost.h"
#include "uart.h"

#define N 200
#define RX_N 128

#define MARK(name) __attribute__((noinline, used)) void name(void) { __asm volatile(""); }
MARK(mark_yield)
MARK(mark_give)
MARK(mark_woken)
MARK(mark_rx)

#define STACK(name, words) static uint32_t name[words] __attribute__((aligned(8)))
static k_task_t tctl, ta, tb, th, tl, tr;
STACK(sctl, 256);
STACK(sa, 128);
STACK(sb, 128);
STACK(sh, 128);
STACK(sl, 128);
STACK(sr, 128);
static k_sem_t done, ping;

static void yielder(void *a)
{
    (void)a;
    for (int i = 0; i < N; i++) {
        mark_yield();
        k_yield();
    }
    k_sem_give(&done);
}

static void high(void *a)
{
    (void)a;
    for (;;) {
        k_sem_take(&ping);
        mark_woken();
    }
}

static void low(void *a)
{
    (void)a;
    for (int i = 0; i < N; i++) {
        mark_give();
        k_sem_give(&ping);
    }
    k_sem_give(&done);
}

static void reader(void *a)
{
    (void)a;
    /* The driver (tools/cycles.py) waits for READY, then sends one byte at a
     * time with a gap, so every byte finds this task blocked in uart_getc().
     * That is the path we want: IRQ -> give -> PendSV -> blocked task runs. */
    uart_write("READY\r\n");
    uart_flush();
    for (int i = 0; i < RX_N; i++) {
        (void)uart_getc();
        mark_rx();
    }
    k_sem_give(&done);
}

static void control(void *a)
{
    (void)a;
    k_task_create(&ta, "yieldA", yielder, 0, sa, 128, 2);
    k_task_create(&tb, "yieldB", yielder, 0, sb, 128, 2);
    k_sem_take(&done);
    k_sem_take(&done);
    k_task_create(&th, "high", high, 0, sh, 128, 4);
    k_task_create(&tl, "low", low, 0, sl, 128, 3);
    k_sem_take(&done);
    k_task_create(&tr, "reader", reader, 0, sr, 128, 2);
    k_sem_take(&done);
    uart_flush();
    k_putc = uart_putc_poll;
    k_printf("BENCH DONE switches=%u\r\n", k_switch_requests);
    semihost_exit(1);
}

int main(void)
{
    uart_init();
    k_init();
    k_sem_init(&done, 0);
    k_sem_init(&ping, 0);
    k_task_create(&tctl, "control", control, 0, sctl, 256, 6);
    k_start();
}
