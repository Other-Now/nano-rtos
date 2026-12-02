/* LM3S6965 vector table and reset handler. */
#include <stdint.h>

extern uint32_t _sidata, _sdata, _edata, _sbss, _ebss, _estack;
int main(void);

void Reset_Handler(void);
void Default_Handler(void);
void HardFault_Handler(void);
void SVC_Handler(void);
void PendSV_Handler(void);
void SysTick_Handler(void);
void UART0_Handler(void) __attribute__((weak, alias("Default_Handler")));

#define IRQ_UART0 5

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Woverride-init"
__attribute__((section(".vectors"), used))
static void (*const vectors[16 + 48])(void) = {
    [0 ... 16 + 47]  = Default_Handler,
    [0]              = (void (*)(void))&_estack,
    [1]              = Reset_Handler,
    [3]              = HardFault_Handler,
    [7 ... 10]       = 0,
    [11]             = SVC_Handler,
    [13]             = 0,
    [14]             = PendSV_Handler,
    [15]             = SysTick_Handler,
    [16 + IRQ_UART0] = UART0_Handler,
};
#pragma GCC diagnostic pop

void Reset_Handler(void)
{
    uint32_t *src = &_sidata, *dst = &_sdata;
    while (dst < &_edata)
        *dst++ = *src++;
    for (dst = &_sbss; dst < &_ebss;)
        *dst++ = 0;
    main();
    for (;;) { }
}

/* Unexpected exception: report which one via IPSR and stop. */
void Default_Handler(void)
{
    for (;;) { }
}
