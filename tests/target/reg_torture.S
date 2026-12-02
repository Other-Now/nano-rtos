/* int reg_torture(uint32_t seed, uint32_t iters)
 *
 * Fill r0-r12 and lr with values derived from seed, then spin checking them.
 * Any context switch that fails to save/restore a register is caught on the
 * next pass. r12 holds the seed; every other register rk holds seed ^ Ck, and
 * is checked by xor-ing it back, comparing with Ck, and xor-ing again.
 * lr is the iteration counter, so it is checked implicitly: a corrupted lr
 * ends the loop early or never.
 * Returns 0 if every pass matched, else 1 + index of the bad register.
 */
    .syntax unified
    .cpu cortex-m3
    .thumb

    .macro CHECK reg, k
    eor     \reg, \reg, r12
    cmp     \reg, #(0x01010101 * \k)
    bne     fail\k
    eor     \reg, \reg, r12
    .endm

    .macro SET reg, k
    eor     \reg, r12, #(0x01010101 * \k)
    .endm

    .section .text.reg_torture,"ax",%progbits
    .global reg_torture
    .type   reg_torture, %function
    .thumb_func
reg_torture:
    push    {r4-r11, lr}
    mov     lr, r1
    mov     r12, r0
    SET r1, 1
    SET r2, 2
    SET r3, 3
    SET r4, 4
    SET r5, 5
    SET r6, 6
    SET r7, 7
    SET r8, 8
    SET r9, 9
    SET r10, 10
    SET r11, 11
loop:
    cmp     r0, r12
    bne     fail0
    CHECK r1, 1
    CHECK r2, 2
    CHECK r3, 3
    CHECK r4, 4
    CHECK r5, 5
    CHECK r6, 6
    CHECK r7, 7
    CHECK r8, 8
    CHECK r9, 9
    CHECK r10, 10
    CHECK r11, 11
    subs    lr, lr, #1
    bne     loop
    movs    r0, #0
    pop     {r4-r11, pc}

    .irp k, 0,1,2,3,4,5,6,7,8,9,10,11
fail\k:
    movs    r0, #(\k + 1)
    pop     {r4-r11, pc}
    .endr
    .size   reg_torture, .-reg_torture
