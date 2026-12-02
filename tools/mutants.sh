#!/usr/bin/env bash
# Do the tests actually catch bugs? Plant one known bug at a time in a scratch
# copy of the tree, rebuild, and expect the named test to FAIL.
# Usage: tools/mutants.sh            (needs arm-gcc, qemu, gcc on PATH)
set -u
ROOT=$(cd "$(dirname "$0")/.." && pwd)
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT

# name | file | sed expression | target that must fail
MUTANTS=(
  "pendsv_drops_r11|port/cm3/context.S|s/stmdb   r0!, {r4-r11}/stmdb   r0!, {r4-r10}/;s/ldmia   r0!, {r4-r11}/ldmia   r0!, {r4-r10}/|test_regs"
  "pendsv_swaps_r4_r5_order|port/cm3/context.S|0,/ldmia   r0!, {r4-r11}/s//ldmia   r0!, {r5-r11}\n    ldr     r4, [r0, #-32]/|test_regs"
  "unsigned_tick_compare|kernel/sched.c|s/return (int32_t)(now - when) >= 0;/return now >= when;/|test_sleep"
  "no_time_slice|kernel/sched.c|s/ready\[cur->prio\] = cur->next;/(void)0;/|test_rr"
  "sem_waiters_lifo|kernel/sched.c|s/(\*pp)->prio >= t->prio/(*pp)->prio > t->prio/|host"
  "give_no_reschedule|kernel/sched.c|/ready_insert(t);/{n;s/reschedule();/(void)0;/}|test_preempt"
  "uart_no_prime|drivers/uart_stellaris.c|s/UART_DR = (uint8_t)c;/(void)c;/|test_uart"
  "uart_init_no_pend|drivers/uart_stellaris.c|s/    NVIC_ISPR0 = 1u << IRQ_UART0;/    \/\* removed \*\//|test_uart"
  "no_canary_check|kernel/sched.c|s/if (cur->stack_base\[0\] != K_STACK_CANARY)/if (0)/|test_overflow"
)

caught=0
for m in "${MUTANTS[@]}"; do
    IFS='|' read -r name file expr target <<<"$m"
    rm -rf "$WORK/t" && cp -r "$ROOT" "$WORK/t" && rm -rf "$WORK/t/build"
    sed -i "$expr" "$WORK/t/$file"
    if cmp -s "$ROOT/$file" "$WORK/t/$file"; then
        echo "BROKEN  $name: sed did not change $file"; continue
    fi
    cd "$WORK/t"
    if [ "$target" = host ]; then
        make -s test-host >/dev/null 2>&1; rc=$?
    else
        if ! make -s all >/dev/null 2>&1; then rc=99; else
            tools/run_tests.sh "$target" >/dev/null 2>&1; rc=$?; fi
    fi
    cd "$ROOT"
    if [ $rc -ne 0 ]; then
        echo "caught  $name (by $target)"; caught=$((caught + 1))
    else
        echo "MISSED  $name (by $target)"
    fi
done
echo "$caught/${#MUTANTS[@]} mutants caught"
[ $caught -eq ${#MUTANTS[@]} ]
