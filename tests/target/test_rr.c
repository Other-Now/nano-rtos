/* Three equal-priority tasks that never yield still all get CPU time:
 * the tick ISR rotates them (1-tick time slice). */
#include "t.h"

#define NSPIN 3
static k_task_t ts[NSPIN], tc;
STACK(ss0, 64);
STACK(ss1, 64);
STACK(ss2, 64);
STACK(sc, 256);
static uint32_t *const stacks[NSPIN] = {ss0, ss1, ss2};
static volatile uint32_t counters[NSPIN];

static void spin(void *a)
{
    volatile uint32_t *c = a;
    for (;;)
        (*c)++;
}

static void checker(void *a)
{
    (void)a;
    k_sleep(150);
    for (int i = 0; i < NSPIN; i++) {
        k_printf("spin%d count=%u run_ticks=%u\r\n", i, counters[i], ts[i].run_ticks);
        T_ASSERT(counters[i] > 0);
        T_ASSERT(ts[i].run_ticks >= 40);   /* fair share is ~50 */
    }
    t_pass("round_robin");
}

int main(void)
{
    static const char *names[NSPIN] = {"spin0", "spin1", "spin2"};
    uart_init();
    k_init();
    for (int i = 0; i < NSPIN; i++)
        k_task_create(&ts[i], names[i], spin, (void *)&counters[i], stacks[i], 64, 2);
    k_task_create(&tc, "checker", checker, 0, sc, 256, 3);
    k_start();
}
