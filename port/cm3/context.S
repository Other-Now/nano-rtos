/* nano-rtos Cortex-M3 context switch, first-task start, fault entry.
 *
 * Stack layout of a task that is switched out (PSP points at R4):
 *
 *   higher addr   xPSR  PC  LR  R12  R3  R2  R1  R0   <- pushed by hardware
 *                 R11 R10 R9 R8 R7 R6 R5 R4           <- pushed by PendSV
 *   lower addr    ^ task->sp
 *
 * On exception entry the core already saved R0-R3, R12, LR, PC and xPSR on
 * the PSP. PendSV only saves the callee-saved R4-R11. No FPU: Cortex-M3 has
 * none. A Cortex-M4F port (TM4C123 LaunchPad) would also have to check
 * EXC_RETURN bit 4 and save S16-S31 for tasks that used the FPU.
 */
    .syntax unified
    .cpu cortex-m3
    .thumb

    .equ KERNEL_BASEPRI, 0x40          @ must match PORT_KERNEL_BASEPRI

/* PendSV runs at the lowest priority, so it only runs after every other ISR
 * has finished, and it always interrupts thread code (PSP). The scheduler
 * has already chosen k_sched.next in C, so no C is called from here. */
    .section .text.PendSV_Handler,"ax",%progbits
    .global PendSV_Handler
    .type   PendSV_Handler, %function
    .thumb_func
PendSV_Handler:
    mrs     r0, psp
    stmdb   r0!, {r4-r11}              @ push callee-saved onto the task stack
    ldr     r3, =k_sched
    mov     r1, #KERNEL_BASEPRI
    msr     basepri_max, r1            @ current/next must be read+written atomically
    ldr     r2, [r3]                   @ r2 = current
    str     r0, [r2]                   @ current->sp = psp
    ldr     r2, [r3, #4]               @ r2 = next
    str     r2, [r3]                   @ current = next
    mov     r1, #0
    msr     basepri, r1
    ldr     r0, [r2]                   @ r0 = next->sp
    ldmia   r0!, {r4-r11}
    msr     psp, r0
    bx      lr                         @ EXC_RETURN 0xFFFFFFFD: thread, PSP
    .size   PendSV_Handler, .-PendSV_Handler

/* SVC #0 starts the first task: pop its software frame, point PSP at the
 * hardware frame, and exception-return into it with EXC_RETURN = thread/PSP. */
    .section .text.SVC_Handler,"ax",%progbits
    .global SVC_Handler
    .type   SVC_Handler, %function
    .thumb_func
SVC_Handler:
    ldr     r3, =k_sched
    ldr     r2, [r3]                   @ current
    ldr     r0, [r2]                   @ current->sp
    ldmia   r0!, {r4-r11}
    msr     psp, r0
    mov     r0, #0
    msr     basepri, r0
    ldr     lr, =0xFFFFFFFD
    bx      lr
    .size   SVC_Handler, .-SVC_Handler

/* Reset MSP to the top of RAM (main()'s stack is never returned to), so the
 * whole MSP region is for ISRs, then trap into SVC_Handler. */
    .section .text.port_start_first,"ax",%progbits
    .global port_start_first
    .type   port_start_first, %function
    .thumb_func
port_start_first:
    ldr     r0, =0xE000ED08            @ VTOR
    ldr     r0, [r0]
    ldr     r0, [r0]                   @ vector[0] = initial MSP
    msr     msp, r0
    cpsie   i
    svc     #0
1:  b       1b
    .size   port_start_first, .-port_start_first

/* Pass the stacked exception frame to C. EXC_RETURN bit 2 says which stack
 * the faulting code was using. */
    .section .text.HardFault_Handler,"ax",%progbits
    .global HardFault_Handler
    .type   HardFault_Handler, %function
    .thumb_func
HardFault_Handler:
    tst     lr, #4
    ite     eq
    mrseq   r0, msp
    mrsne   r0, psp
    b       port_fault_report
    .size   HardFault_Handler, .-HardFault_Handler
