# nano-rtos: results

All numbers below come from `make test`, `make size` and `make bench` on QEMU
8.2.2 (`lm3s6965evb`, Cortex-M3) with arm-none-eabi-gcc 14.2.1 at `-Os`.
**Nothing here was measured on silicon.** No board was used.

## 1. How to read the timing numbers

QEMU is functionally exact but not cycle-accurate, and it does not model the
DWT cycle counter. So there are two kinds of timing number in this document,
and they are labelled every time:

| kind | how it is obtained | trust |
|---|---|---|
| **instructions** | QEMU runs one guest instruction per translation block (`-accel tcg,one-insn-per-tb=on`) and logs every block it executes (`-d exec,int,nochain`). `tools/cycles.py` walks that trace between marker functions. `-icount shift=0` makes the tick follow instruction count, so runs repeat exactly. | **exact** dynamic count of our code on this path |
| **cycles (model)** | Each traced instruction is costed with the Cortex-M3 TRM timing table (zero wait states). Exception entry costs 12 cycles, exception return 10–12, and tail-chaining 6. The model gives a low–high range because the TRM itself has ranges (branch refill P = 1..3, load/store pipelining, MSR/MRS 1..2). | **estimate**. Real flash wait states (TM4C123 at 80 MHz) would add to it. |

Two trace-parsing details that matter for correctness:

- QEMU logs some blocks that it then abandons because an interrupt is pending
  ("Stopped execution of TB chain before ..."), and runs them again later.
  Without dropping those lines, `mark_yield` was counted 404 times for 400 calls.
- Samples where a SysTick interrupt lands inside the window are dropped and
  counted, not averaged in.

## 2. Context switch and latency (`make bench`)

| path | instructions (exact) | cycles (model) | samples |
|---|---:|---:|---:|
| PendSV handler, entry to exception return | **15** (every sample) | 54–68 incl. 12 entry + 10–12 exit; the handler body alone is 32–44 | 1,066 |
| `k_yield()` task A → task B running, marker to marker | **57** (398 of 399) | 108–161 | 399 |
| `k_sem_give()` → blocked higher-priority task running | **68** (200 of 200) | 125–184 | 200 |
| UART RX IRQ entry → blocked reader task running its code | **125** (mode; 95–180) | 214–323 + the 12-cycle hardware entry already included | 90 (38 dropped: a tick in the window) |

**Cross-check against another compiler.** GitHub CI runs Ubuntu's
arm-none-eabi-gcc 13.2.1; local runs use 14.2.1. Results:

- PendSV 15, yield 57, semaphore wake 68, longest masked window 55: identical.
- Kernel flash: identical at 1,514 B.
- UART IRQ → task: 126 instructions on gcc 13 vs 125 on gcc 14.
- Demo image: 3,884 B vs 3,872 B.

Interrupt latency has two parts:

- **Hardware:** 12 cycles from IRQ assertion to the first ISR instruction (TRM
  figure, zero wait states). This cannot be measured in QEMU.
- **Added by the kernel:** at most the longest BASEPRI-masked window. Across
  4,274 windows in the bench run:

| function holding the mask | longest window (instructions) |
|---|---:|
| `k_sem_take` (blocking path) | **55** (≤ 112 cycles, model) |
| `k_tick` | 53 |
| `k_task_exit` | 46 |
| `k_sem_give` | 44 |
| `k_task_create` | 39 |
| `k_yield` | 32 |
| `uart_putc` / `uart_getc` | 17 / 14 |
| `PendSV_Handler` | 7 |

These are *observed* maxima for this workload. They are not worst-case bounds.
Three loops run with interrupts masked and grow with load:

- the sleeper-list insert (O(sleepers));
- the semaphore wait-list insert (O(waiters));
- the tick's wake loop (O(tasks expiring on that tick)).

Interrupts at priority 0x00 or 0x20 are above `PORT_KERNEL_BASEPRI` (0x40).
The kernel never masks them, so it adds **0** latency to them. They are not
allowed to call the kernel.

## 3. Footprint (`make size`, linked demo image after `--gc-sections`)

| component | flash (B) | RAM (B) |
|---|---:|---:|
| kernel `sched.c` | 1,072 | 416 (256 idle stack + 36 idle TCB + 124 kernel state) |
| port, C (`port.c`: stack frame, SysTick, fault report) | 320 | 0 |
| port, asm (`context.S`: PendSV, SVC, start, HardFault entry) | 122 | 0 |
| **kernel total** | **1,514** | **416** |
| UART driver | 626 | 392 (64 B RX ring + 256 B TX ring + state) |
| kprintf + memset/memcpy | 404 | 4 |
| startup + 64-entry vector table | 322 | 0 |
| merged string literals (all files) | 472 | 0 |
| demo app (shell + heartbeat) | 534 | 1,612 |
| **whole demo image** | **3,872** text + 4 data | 2,428 |

Per task: a 36-byte TCB, plus its stack. A switched-out task stores 64 bytes of
context on its own stack: 8 words pushed by hardware and R4–R11 pushed by
PendSV. The minimum allowed stack is 128 bytes.

## 4. Tests

| suite | what it proves | result |
|---|---|---|
| host `test_sched` (gcc, ASan + UBSan) | priority pick, yield rotation, tick time slice, sleep order + 2^32 wrap, semaphore waiter order (priority then FIFO), direct token hand-off, create-after-start preemption, canary panic, bad params | 45/45 checks |
| host `test_ringbuf` | full/empty edges, FIFO order, free-running counter wrap | 13,018/13,018 checks |
| QEMU `test_preempt` | give to higher priority preempts immediately (`1H2`); give to equal priority does not (`3M4`) | pass |
| QEMU `test_rr` | 3 never-yielding equal-priority tasks each get 50 of 150 ticks | pass |
| QEMU `test_sleep` | wake order 10/20/30 and exact tick counts, crossing `0xFFFFFFFF → 0` | pass |
| QEMU `test_regs` | asm loop keeps r0–r12 and lr live and checks them every pass; preempted about 180–350 times by a task that overwrites r4–r11 | pass |
| QEMU `test_uart` (early and late input) | 2,048 RX bytes in order with 0 drops; 300-byte TX line (bigger than the ring) intact; ≥ 300 TX interrupts | pass |
| QEMU `test_overflow` | stack overrun caught on the next tick; panic names the task | pass |
| `tools/mutants.sh` | 9 planted bugs (PendSV drops r11, wrong pop order, unsigned tick compare, no time slice, LIFO waiters, give without reschedule, UART not primed, UART init not pended, no canary check) | **9/9 caught** |

## 5. Finding: the lost first byte (a real bug, found by the bench)

**Symptom.** The bench hung forever in its UART phase whenever its input was
written before QEMU started. The same image finished every time when the input
arrived 3 s later. The trace showed zero UART interrupts. `test_uart` had been
passing only by luck: the runner generated its payload with Python, and starting
Python delayed the pipe by about 20 ms, which was past `uart_init()`.

**Cause.**
1. A byte reaches the receive register before `uart_init()` runs, and RXRIS is
   latched.
2. `uart_init()` does the usual `ICR = 0x7FF` "clear stale interrupts". That
   clears RXRIS, but the byte is still in the register.
3. With the FIFOs off, the PL011 raises the RX interrupt only when a new byte
   arrives.
4. QEMU's serial backend is flow-controlled, so it never delivers that new byte
   while the register is full. Result: deadlock, with the reader asleep forever.

On silicon the next byte would still arrive. It would overrun (OE set) and the
first byte would be lost, so the same bug shows up as silent data loss instead.

**Proof.** Removing only the `ICR` write made early input work in 3 of 3 runs.

**Fix** (`drivers/uart_stellaris.c`):
1. The ISR drains while `FR.RXFE` is clear. It treats the interrupt as a hint
   and does not trust the latched MIS bit.
2. `uart_init()` pends the UART IRQ once in software (`NVIC_ISPR0`), so a byte
   that arrived before init is drained.

**Regression.** `run_tests.sh` now runs `test_uart` twice: `early` (input ready
before boot) and `late`. Removing the pend is mutant 8, and the test catches it.

## 6. Smaller things worth knowing

- `static inline` was not enough. At `-Os`, GCC emitted `port_crit_enter` as an
  out-of-line function (the trace attributed every masked window to it). It is
  now `always_inline`.
- `make` on the `/mnt/d` WSL mount reported "clock skew" and silently skipped a
  rebuild. Bench numbers here come from a clean build.
- "Timer with period zero, disabling" on stderr is printed by QEMU's
  `lm3s6965evb` board model at reset, even for a 3-instruction image that
  touches no timer. It is not from this code.
- QEMU drained 2,048 RX bytes in about 1,960 interrupts: the ISR sometimes found
  a second byte already waiting. This is an emulator artefact of instant
  delivery; on silicon at 115200 baud it would be one interrupt per byte.

## 7. Not done / limits

- No silicon. Everything ran on QEMU. Porting to the TM4C123 LaunchPad
  (Cortex-M4F) needs: RCGCUART/RCGCGPIO clock gating, the PLL set to 80 MHz,
  flash wait states, and, in PendSV, a check of EXC_RETURN bit 4 to save
  S16–S31 for tasks that used the FPU (lazy stacking).
- No measured cycles. `DWT->CYCCNT` would give them on hardware.
- No mutex or priority inheritance. Semaphores only, so priority inversion is
  possible.
- No timeouts on `k_sem_take`.
- No MPU stack guard. The canary detects an overflow on the next tick; it does
  not prevent the corruption.
- Tasks run privileged.
- UART FIFOs are off (one interrupt per byte). Enabling the 16-byte FIFO plus
  the RX-timeout interrupt is the throughput upgrade.
