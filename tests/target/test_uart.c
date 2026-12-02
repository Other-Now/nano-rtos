/* Interrupt-driven UART, both directions.
 * RX: the runner pipes RX_N bytes of a known pattern into QEMU's UART0. Every
 *     byte must arrive in order, with none dropped.
 * TX: then 300 characters are queued, more than the 256-byte TX ring, so the
 *     writer must sleep on tx_space. The runner checks that the whole line came
 *     out, and we check that the TX interrupt really did the sending. */
#include "t.h"

#define RX_N 2048u
#define TX_N 300u

static k_task_t tr;
STACK(sr, 256);

static uint8_t pattern(uint32_t i) { return (uint8_t)('A' + (i * 7u) % 26u); }

static void reader(void *a)
{
    (void)a;
    for (uint32_t i = 0; i < RX_N; i++) {
        uint8_t b = uart_getc();
        if (b != pattern(i)) {
            k_printf("byte %u: got %x want %x\r\n", i, b, pattern(i));
            T_ASSERT(0);
        }
    }
    uart_write("TX:");
    for (uint32_t i = 0; i < TX_N; i++)
        uart_putc((char)pattern(i));
    uart_write("\r\n");
    uart_flush();
    k_printf("rx_bytes=%u rx_irqs=%u rx_drops=%u tx_bytes=%u tx_irqs=%u stack_free=%u words\r\n",
             uart_stats.rx_bytes, uart_stats.rx_irqs, uart_stats.rx_drops,
             uart_stats.tx_bytes, uart_stats.tx_irqs, k_stack_free(&tr));
    uart_flush();
    T_ASSERT(uart_stats.rx_bytes == RX_N && uart_stats.rx_drops == 0);
    T_ASSERT(uart_stats.tx_irqs >= TX_N);
    t_pass("uart");
}

int main(void)
{
    uart_init();
    k_init();
    k_task_create(&tr, "reader", reader, 0, sr, 256, 2);
    k_start();
}
