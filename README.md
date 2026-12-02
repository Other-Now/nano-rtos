# nano-rtos

A small preemptive RTOS for ARM Cortex-M3, written from scratch in C with a
hand-written Thumb-2 context switch. It runs on QEMU's `lm3s6965evb` board, a
TI Stellaris LM3S6965. The board's UART0 is the same PL011-derived block, at
the same address, as on the TM4C123 LaunchPad.

- **Scheduler:** 8 fixed priorities. O(1) pick: a ready bitmap plus one `CLZ`
  instruction. Round-robin time slicing among equal priorities, tick-based
  sleep (wrap-safe), and counting semaphores that hand the token directly to
  the highest-priority waiter.
- **Context switch:** PendSV at the lowest priority, 15 instructions. The
  scheduler picks the next task in C beforehand, so the assembly only swaps
  stack pointers. An SVC starts the first task.
- **Critical sections:** BASEPRI, not PRIMASK. Interrupts above the kernel
  threshold are never masked, so the kernel adds zero latency to them.
- **Drivers:** interrupt-driven UART (RX and TX on SPSC rings, with tasks
  sleeping on semaphores) and SysTick.
- **Diagnostics:** stack canary checked every tick, a stack high-water mark
  shown by `ps`, and a HardFault handler that prints the stacked PC/LR and CFSR.

About 550 lines of kernel, port and driver code: `kernel/sched.c` 284,
`port/cm3/context.S` 91, `drivers/uart_stellaris.c` 175.

## Results (QEMU; full method and caveats in [docs/RESULTS.md](docs/RESULTS.md))

| | instructions (exact, from trace) | cycles (TRM model, not silicon) |
|---|---:|---:|
| PendSV context switch | 15 | 54–68 incl. exception entry and exit |
| `k_yield()` task → task | 57 | 108–161 |
| semaphore give → higher-priority task running | 68 | 125–184 |
| UART RX IRQ → blocked reader task running | 125 | 214–323 |
| longest kernel interrupt-masked window | 55 (`k_sem_take`) | ≤ 112 |

Footprint: **kernel 1,514 B flash, 416 B RAM** (of which 256 B is the idle
stack). The whole demo with UART driver and shell is 3.9 KB flash. Each task
costs a 36 B TCB plus its stack.

Tests: 45 scheduler checks and a ring-buffer suite on the host (ASan/UBSan),
7 QEMU target runs, and 9 of 9 planted bugs caught by `tools/mutants.sh`.

The bench found a real driver bug: a UART byte that arrives before
`uart_init()` is never read. See [RESULTS.md §5](docs/RESULTS.md#5-finding-the-lost-first-byte-a-real-bug-found-by-the-bench).

## Build and run

Needs `arm-none-eabi-gcc`, `qemu-system-arm`, `gcc`, `python3`
(Ubuntu: `apt install gcc-arm-none-eabi qemu-system-arm`).

```sh
make              # all images, -Wall -Wextra -Werror
make test         # host unit tests + QEMU target tests
make bench        # instruction-trace measurements -> build/bench.json
make size         # flash/RAM per component
make run          # UART shell: ps | stats | uptime   (Ctrl-A X quits)
tools/mutants.sh  # plant 9 bugs, check that each is caught
```

## Layout

```
kernel/sched.c          ready queue, sleep list, semaphores, tick (portable C)
port/cm3/context.S      PendSV switch, SVC first-task start, HardFault entry
port/cm3/port_impl.h    BASEPRI critical sections, PendSV pend (inline)
port/cm3/port.c         initial stack frame, SysTick + priorities, fault report
port/cm3/startup.c      vector table, reset handler
drivers/uart_stellaris.c  interrupt-driven UART0
tests/host/             scheduler + ring tests against a stub port
tests/target/           QEMU tests (semihosting exit code = verdict)
bench/bench.c           marker-instrumented workload for tools/cycles.py
```

## Context-switch frame

```
 high  xPSR PC LR R12 R3 R2 R1 R0    <- stacked by hardware on exception entry
       R11 R10 R9 R8 R7 R6 R5 R4     <- stmdb by PendSV
 low   ^ task->sp (offset 0 of the TCB)
```
