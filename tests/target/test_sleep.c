/* Sleepers wake in deadline order, on exactly the right tick, including
 * across the 2^32 wrap of the tick counter. */
#include "t.h"

static k_task_t t[3], tc;
STACK(s0, 128);
STACK(s1, 128);
STACK(s2, 128);
STACK(sc, 256);
static uint32_t *const stacks[3] = {s0, s1, s2};
static const uint32_t delays[3] = {30, 10, 20};   /* created in this order */
static uint32_t t0[3], t1[3];
static volatile int order[3], nwoke;

static void sleeper(void *a)
{
    int i = (int)(uintptr_t)a;
    t0[i] = k_ticks;
    k_sleep(delays[i]);
    t1[i] = k_ticks;
    order[nwoke++] = (int)delays[i];
    for (;;)
        k_sleep(1000);
}

static void checker(void *a)
{
    (void)a;
    k_sleep(50);
    T_ASSERT(nwoke == 3);
    T_ASSERT(order[0] == 10 && order[1] == 20 && order[2] == 30);
    for (int i = 0; i < 3; i++) {
        k_printf("delay %u: slept %08x -> %08x (%u ticks)\r\n",
                 delays[i], t0[i], t1[i], t1[i] - t0[i]);
        T_ASSERT(t1[i] - t0[i] == delays[i]);
    }
    T_ASSERT(t1[0] < t0[0]);                     /* really crossed the wrap */
    t_pass("sleep");
}

int main(void)
{
    static const char *names[3] = {"s30", "s10", "s20"};
    uart_init();
    k_init();
    k_ticks = 0xFFFFFFF0u;                       /* wrap 16 ticks in */
    for (int i = 0; i < 3; i++)
        k_task_create(&t[i], names[i], sleeper, (void *)(uintptr_t)i, stacks[i], 128, 2);
    k_task_create(&tc, "checker", checker, 0, sc, 256, 1);
    k_start();
}
