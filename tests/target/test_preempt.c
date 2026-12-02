/* A semaphore give to a higher-priority waiter preempts the giver at once.
 * A give to an equal-priority waiter does not; the waiter runs at the next
 * yield. */
#include "t.h"

static k_task_t th, tl, tm;
STACK(sh, 128);
STACK(sl, 256);
STACK(sm, 128);
static k_sem_t s_hi, s_eq;
static char seq[16];
static volatile int n;

static void rec(char c) { seq[n++] = c; }

static void high(void *a)
{
    (void)a;
    k_sem_take(&s_hi);
    rec('H');
    k_sem_take(&s_hi);              /* park forever */
}

static void mid(void *a)            /* same priority as low */
{
    (void)a;
    k_sem_take(&s_eq);
    rec('M');
    k_sem_take(&s_eq);
}

static void low(void *a)
{
    (void)a;
    rec('1');
    k_sem_give(&s_hi);              /* must switch to high before returning */
    rec('2');
    T_ASSERT(n == 3 && seq[0] == '1' && seq[1] == 'H' && seq[2] == '2');
    T_ASSERT(th.state == K_BLOCKED);

    k_sem_give(&s_eq);              /* equal priority: no preemption */
    rec('3');
    k_yield();                      /* now mid gets the CPU */
    rec('4');
    T_ASSERT(n == 6 && seq[3] == '3' && seq[4] == 'M' && seq[5] == '4');
    k_printf("sequence %c%c%c%c%c%c\r\n", seq[0], seq[1], seq[2], seq[3], seq[4], seq[5]);
    t_pass("preempt");
}

int main(void)
{
    uart_init();
    k_init();
    k_sem_init(&s_hi, 0);
    k_sem_init(&s_eq, 0);
    k_task_create(&th, "high", high, 0, sh, 128, 3);
    k_task_create(&tm, "mid", mid, 0, sm, 128, 1);
    k_task_create(&tl, "low", low, 0, sl, 256, 1);
    k_start();
}
