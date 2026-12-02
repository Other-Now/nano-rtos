/* Context-switch integrity: two equal-priority tasks run reg_torture() (all
 * of r0-r12 and lr live, checked every pass) while a higher-priority task wakes
 * every tick and overwrites r4-r11. Every tick therefore preempts a torture
 * loop at an arbitrary instruction. A single register PendSV failed to save or
 * restore makes the next check fail. */
#include "t.h"

int reg_torture(uint32_t seed, uint32_t iters);

#define ITERS 3000000u
static k_task_t ta, tb, td;
STACK(sa, 128);
STACK(sb, 128);
STACK(sd, 256);
static volatile int result[2] = {-1, -1};
static volatile uint32_t disturbs;

static void torture(void *a)
{
    int i = (int)(uintptr_t)a;
    result[i] = reg_torture(i ? 0x5A5A0000u : 0xC3C30000u, ITERS);
    for (;;)
        k_sleep(1000);
}

static void disturber(void *a)
{
    (void)a;
    while (result[0] < 0 || result[1] < 0) {
        k_sleep(1);
        disturbs++;
        __asm volatile(
            "mov r4, #0x44\n\tmov r5, #0x55\n\tmov r6, #0x66\n\tmov r7, #0x77\n\t"
            "mov r8, #0x88\n\tmov r9, #0x99\n\tmov r10, #0xAA\n\tmov r11, #0xBB"
            ::: "r4", "r5", "r6", "r7", "r8", "r9", "r10", "r11");
    }
    k_printf("torture A=%d B=%d, disturber woke %u times, %u switches requested\r\n",
             result[0], result[1], disturbs, k_switch_requests);
    T_ASSERT(result[0] == 0 && result[1] == 0);
    T_ASSERT(disturbs > 100);
    t_pass("registers");
}

int main(void)
{
    uart_init();
    k_init();
    k_task_create(&ta, "tortA", torture, (void *)0, sa, 128, 2);
    k_task_create(&tb, "tortB", torture, (void *)1, sb, 128, 2);
    k_task_create(&td, "disturb", disturber, 0, sd, 256, 3);
    k_start();
}
