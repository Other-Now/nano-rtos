/* Demo image: a UART shell plus a heartbeat task.
 *   make run   then type: help | ps | stats | uptime   (Ctrl-A X quits QEMU) */
#include "kernel.h"
#include "kprintf.h"
#include "uart.h"

#define STACK(name, words) static uint32_t name[words] __attribute__((aligned(8)))
static k_task_t tshell, tbeat;
STACK(sshell, 256);
STACK(sbeat, 128);
static volatile uint32_t beats;

static const char *state_name(uint8_t s)
{
    static const char *const n[] = {"READY", "SLEEP", "BLOCK", "DEAD"};
    return s < 4 ? n[s] : "?";
}

static int streq(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}

static void cmd_ps(void)
{
    k_printf("%10s %4s %6s %9s %10s\r\n", "TASK", "PRIO", "STATE", "RUN_TICKS", "STACK_FREE");
    for (uint32_t i = 0; i < k_ntasks; i++) {
        k_task_t *t = k_tasks[i];
        k_printf("%10s %4u %6s %9u %5u/%4u\r\n", t->name, t->prio, state_name(t->state),
                 t->run_ticks, k_stack_free(t), t->stack_words);
    }
}

static void shell(void *a)
{
    (void)a;
    char line[32];
    uint32_t n = 0;
    uart_write("\r\nnano-rtos shell. try: help ps stats uptime\r\n> ");
    for (;;) {
        char c = (char)uart_getc();
        if (c == '\r' || c == '\n') {
            line[n] = 0;
            uart_write("\r\n");
            if (n == 0) {
            } else if (streq(line, "ps")) {
                cmd_ps();
            } else if (streq(line, "stats")) {
                k_printf("switch requests %u, rx irqs %u, tx irqs %u, rx drops %u\r\n",
                         k_switch_requests, uart_stats.rx_irqs, uart_stats.tx_irqs,
                         uart_stats.rx_drops);
            } else if (streq(line, "uptime")) {
                k_printf("%u ticks, %u heartbeats\r\n", k_ticks, beats);
            } else {
                uart_write("commands: ps stats uptime\r\n");
            }
            n = 0;
            uart_write("> ");
        } else if (n < sizeof line - 1) {
            line[n++] = c;
            uart_putc(c);                       /* echo */
        }
    }
}

static void heartbeat(void *a)
{
    (void)a;
    for (;;) {
        k_sleep(1000);
        beats++;
    }
}

int main(void)
{
    uart_init();
    k_init();
    k_task_create(&tshell, "shell", shell, 0, sshell, 256, 2);
    k_task_create(&tbeat, "heartbeat", heartbeat, 0, sbeat, 128, 1);
    k_start();
}
