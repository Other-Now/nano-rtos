/* A task that overruns its stack is caught on the next tick by the canary
 * check, and the panic names the guilty task. The overrun lands in a guard
 * array placed directly below the stack, so nothing else gets corrupted while
 * we wait for the tick. Detection only; real protection needs an MPU guard
 * region (Cortex-M3 has an 8-region MPU). */
#include "t.h"

static struct {
    uint32_t guard[64];
    uint32_t stack[64];
} region __attribute__((aligned(8)));

static k_task_t th;

static int streq(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}

void app_panic_hook(const char *why, const char *who)
{
    if (streq(why, "stack overflow") && streq(who, "hog")) {
        k_printf("PASS overflow\r\n");
        semihost_exit(1);
    }
}

static void hog(void *a)
{
    (void)a;
    volatile uint32_t big[80];          /* 320 bytes in a 256-byte stack */
    for (uint32_t i = 0; i < 80; i++)
        big[i] = i;
    for (;;)
        (void)big[0];
}

int main(void)
{
    uart_init();
    k_init();
    k_task_create(&th, "hog", hog, 0, region.stack, 64, 2);
    k_start();
}
