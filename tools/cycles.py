#!/usr/bin/env python3
"""Measure kernel paths in build/bench.elf from a QEMU instruction trace.

QEMU is not cycle-accurate and has no DWT cycle counter, so two different
numbers come out of this script:

  instructions  EXACT. QEMU runs with one instruction per translation block
                (-accel tcg,one-insn-per-tb=on) and logs every block it runs
                (-d exec,nochain), so the trace is the real dynamic instruction
                stream of our code.
  cycles        A MODEL, not a measurement. Each traced instruction is costed
                with the Cortex-M3 TRM timing table (zero-wait-state memory),
                and exception entry, exit and tail-chaining get their documented
                costs. A range is given because the TRM itself gives ranges:
                branch refill P = 1..3, and load/store pipelining.

Windows measured (marker functions are defined in bench/bench.c):
  pendsv       PendSV_Handler entry -> exception return (the context switch)
  yield        mark_yield in task A -> mark_yield in task B (full k_yield path)
  sem_wake     mark_give in low task -> mark_woken in preempting high task
  irq_to_task  UART0 IRQ entry -> mark_rx in the reader task it unblocked
  crit         every BASEPRI-masked window (msr BASEPRI_MAX .. msr BASEPRI),
               i.e. how long the kernel can delay a kernel-aware interrupt
"""
import json
import os
import re
import statistics
import subprocess
import sys
import tempfile
import time
from collections import Counter

QEMU = os.environ.get("QEMU", "qemu-system-arm")
OBJDUMP = os.environ.get("OBJDUMP", "arm-none-eabi-objdump")
RX_BYTES = 128

EXC_UART0 = 16 + 5
EXC_PENDSV = 14
EXC_SYSTICK = 15

# Cortex-M3 TRM r2p1, table 18-1: (low, high) cycles. P (pipeline refill) is
# 1..3, B (barrier) is taken as 1..3.
ENTRY = (12, 12)          # exception entry, zero-wait-state
EXIT = (10, 12)           # exception return (unstacking)
TAILCHAIN = (6, 6)        # return straight into another pending exception
P = (1, 3)


def disassemble(elf):
    """pc -> (size, mnemonic, operands, symbol)."""
    out = subprocess.run([OBJDUMP, "-d", elf], check=True, capture_output=True,
                         text=True).stdout
    insns, sym = {}, "?"
    for line in out.splitlines():
        m = re.match(r"^[0-9a-f]+ <(.+)>:$", line)
        if m:
            sym = m.group(1)
            continue
        m = re.match(r"^\s+([0-9a-f]+):\t([0-9a-f ]+?)\s*\t(\S+)\s*(.*)$", line)
        if not m:
            continue
        raw = m.group(2).split()
        size = sum(len(h) // 2 for h in raw)
        insns[int(m.group(1), 16)] = (size, m.group(3), m.group(4), sym)
    return insns


def symbols(elf):
    out = subprocess.run([OBJDUMP, "-t", elf], check=True, capture_output=True,
                         text=True).stdout
    syms = {}
    for line in out.splitlines():
        parts = line.split()
        if len(parts) >= 6 and parts[2] in ("F", "O") or (len(parts) >= 5 and "F" in parts):
            try:
                syms[parts[-1]] = int(parts[0], 16) & ~1
            except ValueError:
                pass
    return syms


def run_trace(elf, log):
    cmd = [QEMU, "-M", "lm3s6965evb", "-display", "none", "-monitor", "none",
           "-serial", "stdio", "-semihosting-config", "enable=on,target=native",
           "-accel", "tcg,one-insn-per-tb=on", "-icount", "shift=0", "-d", "exec,int,nochain",
           "-D", log, "-kernel", elf]
    p = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                         stderr=subprocess.STDOUT)
    seen = b""
    while b"READY" not in seen:
        ch = p.stdout.read(1)
        if not ch:
            sys.exit("bench exited before READY")
        seen += ch
    for _ in range(RX_BYTES):          # one byte at a time: reader is blocked
        p.stdin.write(b"r")
        p.stdin.flush()
        time.sleep(0.02)
    p.stdin.close()
    rest = p.stdout.read()
    rc = p.wait(timeout=120)
    sys.stderr.write((seen + rest).decode(errors="replace"))
    if rc != 0:
        sys.exit(f"bench image failed (rc={rc})")


def parse(log):
    """Event list: ('I', pc) | ('X', exc) | ('R',). Drops log lines for blocks
    QEMU announced but did not execute (it re-runs them after the interrupt)."""
    ev = []
    trace_re = re.compile(r"^Trace \d+: \S+ \[[0-9a-f]+/([0-9a-f]+)/")
    stop_re = re.compile(r"^Stopped execution of TB chain before \S+ \[([0-9a-f]+)\]")
    take_re = re.compile(r"\.\.\.taking pending \S+ exception (\d+)")
    with open(log, errors="replace") as f:
        for line in f:
            m = trace_re.match(line)
            if m:
                ev.append(("I", int(m.group(1), 16)))
                continue
            m = stop_re.match(line)
            if m:
                pc = int(m.group(1), 16)
                if ev and ev[-1] == ("I", pc):
                    ev.pop()                       # announced, never ran
                continue
            m = take_re.search(line)
            if m:
                ev.append(("X", int(m.group(1))))
                continue
            if line.startswith("Exception return:"):
                ev.append(("R",))
    return ev


def nregs(ops):
    m = re.search(r"\{([^}]*)\}", ops)
    return len(m.group(1).split(",")) if m else 1


def insn_cost(insn, taken):
    size, mn, ops, _ = insn
    base = mn.split(".")[0]
    has_pc = "pc" in ops.split(",")[0] or re.search(r"\{[^}]*\bpc\b", ops)
    if base in ("push", "stmdb", "stmia", "stm"):
        n = nregs(ops)
        return (1 + n, 1 + n)
    if base in ("pop", "ldmia", "ldm", "ldmdb"):
        n = nregs(ops)
        if has_pc:
            return (1 + n + P[0], 1 + n + P[1])
        return (1 + n, 1 + n)
    if re.match(r"^(b|bl|bx|blx|cbz|cbnz)$", base) or re.match(r"^b(eq|ne|cs|cc|hs|lo|mi|pl|vs|vc|hi|ls|ge|lt|gt|le)$", base):
        return (1 + P[0], 1 + P[1]) if taken else (1, 1)
    if base.startswith("ldr") or base.startswith("str"):
        if base in ("ldrd", "strd"):
            return (3, 3)
        if base.startswith("ldr") and has_pc:
            return (2 + P[0], 2 + P[1])
        return (1, 2)                       # 1 when pipelined with a neighbour
    if base in ("msr", "mrs") or base.startswith("cps"):
        return (1, 2)
    if base in ("isb", "dsb", "dmb"):
        return (2, 4)
    if base in ("udiv", "sdiv"):
        return (2, 12)
    if base == "it" or base.startswith("it"):
        return (0, 1)                       # IT can fold into the previous op
    return (1, 1)


class Window:
    def __init__(self):
        self.insns = 0
        self.cyc = [0, 0]
        self.excs = set()

    def add(self, c):
        self.cyc[0] += c[0]
        self.cyc[1] += c[1]


def walk(ev, insns):
    """Cost every event once; yield (index, kind, payload, cost)."""
    out = []
    for i, e in enumerate(ev):
        if e[0] == "I":
            pc = e[1]
            insn = insns.get(pc)
            if insn is None:
                out.append((e, None, (1, 1)))
                continue
            nxt = next((x for x in ev[i + 1:i + 3] if x[0] == "I"), None)
            taken = nxt is not None and nxt[1] != pc + insn[0]
            out.append((e, insn, insn_cost(insn, taken)))
        elif e[0] == "X":
            prev = ev[i - 1] if i else None
            out.append((e, None, TAILCHAIN if prev == ("R",) else ENTRY))
        else:
            nxt = ev[i + 1] if i + 1 < len(ev) else None
            out.append((e, None, (0, 0) if nxt and nxt[0] == "X" else EXIT))
    return out


def measure(costed, sym):
    pc_of = {k: v for k, v in sym.items()}
    res = {"pendsv": [], "yield": [], "sem_wake": [], "irq_to_task": []}
    crit = []
    open_ = {}                         # window name -> Window
    crit_open = None
    exc_stack = []

    def close(name, clean=True):
        w = open_.pop(name, None)
        if w is not None:
            res[name].append(w)

    for e, insn, c in costed:
        # 1) start / end windows on this event
        if e[0] == "I":
            pc = e[1]
            if pc == pc_of["mark_yield"]:
                close("yield")
                open_["yield"] = Window()
            elif pc == pc_of["mark_give"]:
                open_.pop("sem_wake", None)
                open_["sem_wake"] = Window()
            elif pc == pc_of["mark_woken"]:
                close("sem_wake")
                open_.pop("yield", None)
            elif pc == pc_of["mark_rx"]:
                close("irq_to_task")
            if pc == pc_of.get("mark_give") or pc == pc_of.get("mark_rx"):
                open_.pop("yield", None)
        elif e[0] == "X":
            exc_stack.append(e[1])
            if e[1] == EXC_UART0:            # restart: last UART IRQ before mark_rx (TX IRQs share it)
                open_["irq_to_task"] = Window()
            if e[1] == EXC_PENDSV:
                open_["pendsv"] = Window()

        # 2) charge the event to every open window
        for w in list(open_.values()) + ([crit_open] if crit_open else []):
            w.add(c)
            if e[0] == "I":
                w.insns += 1
            elif e[0] == "X":
                w.excs.add(e[1])

        # 3) windows that end after this event
        if e[0] == "R":
            top = exc_stack.pop() if exc_stack else None
            if top == EXC_PENDSV:
                close("pendsv")
        if e[0] == "I" and insn is not None and insn[1] == "msr":
            reg = insn[2].split(",")[0].strip().upper()
            if reg == "BASEPRI_MAX" and crit_open is None:
                crit_open = Window()
                crit_open.insns = 1
                crit_open.add(c)
                crit_open.where = insn[3]
            elif reg == "BASEPRI" and crit_open is not None:
                crit.append(crit_open)
                crit_open = None
    return res, crit


def summarize(ws, exclude=()):
    clean = [w for w in ws if not (w.excs & set(exclude))]
    if not clean:
        return None
    ins = [w.insns for w in clean]
    lo = [w.cyc[0] for w in clean]
    hi = [w.cyc[1] for w in clean]
    return {
        "samples": len(clean), "dropped": len(ws) - len(clean),
        "insns_min": min(ins), "insns_median": int(statistics.median(ins)),
        "insns_max": max(ins),
        "cycles_model_low": int(statistics.median(lo)),
        "cycles_model_high": int(statistics.median(hi)),
        "insns_histogram": dict(sorted(Counter(ins).items())),
    }


def main():
    elf = sys.argv[1] if len(sys.argv) > 1 else "build/bench.elf"
    insns = disassemble(elf)
    sym = symbols(elf)
    with tempfile.TemporaryDirectory() as d:
        log = os.path.join(d, "trace.log")
        run_trace(elf, log)
        ev = parse(log)
    costed = walk(ev, insns)
    res, crit = measure(costed, sym)

    report = {
        # SysTick landing inside a window inflates it; drop those samples.
        "pendsv": summarize(res["pendsv"], exclude=(EXC_SYSTICK, EXC_UART0)),
        "yield": summarize(res["yield"], exclude=(EXC_SYSTICK, EXC_UART0)),
        "sem_wake": summarize(res["sem_wake"], exclude=(EXC_SYSTICK, EXC_UART0)),
        "irq_to_task": summarize(res["irq_to_task"], exclude=(EXC_SYSTICK,)),
    }
    worst = max(crit, key=lambda w: w.insns)
    by_fn = {}
    for w in crit:
        by_fn[w.where] = max(by_fn.get(w.where, 0), w.insns)
    report["crit"] = {
        "windows": len(crit), "insns_max": worst.insns,
        "cycles_model_high_of_max": worst.cyc[1], "max_in": worst.where,
        "max_insns_by_function": dict(sorted(by_fn.items(), key=lambda kv: -kv[1])),
    }
    report["trace_instructions"] = sum(1 for e in ev if e[0] == "I")

    labels = {
        "pendsv": "PendSV context switch (handler only)",
        "yield": "k_yield, task A -> task B running",
        "sem_wake": "k_sem_give -> higher-prio waiter running",
        "irq_to_task": "UART RX IRQ entry -> reader task running",
    }
    print(f"{'path':44} {'insns (exact)':>14} {'cycles (model)':>15} {'samples':>8}")
    for k, lab in labels.items():
        r = report[k]
        if r is None:
            print(f"{lab:44} {'n/a':>14}")
            continue
        ins = str(r["insns_median"]) if r["insns_min"] == r["insns_max"] else \
            f"{r['insns_median']} ({r['insns_min']}-{r['insns_max']})"
        print(f"{lab:44} {ins:>14} {str(r['cycles_model_low']) + '-' + str(r['cycles_model_high']):>15} "
              f"{r['samples']:>8}")
    c = report["crit"]
    print(f"\nlongest BASEPRI-masked window: {c['insns_max']} instructions "
          f"(<= {c['cycles_model_high_of_max']} cycles, model), in {c['max_in']}, "
          f"over {c['windows']} windows")
    for fn, n in c["max_insns_by_function"].items():
        print(f"    {fn:28} {n:4} insns")
    os.makedirs("build", exist_ok=True)
    with open("build/bench.json", "w") as f:
        json.dump(report, f, indent=2)


if __name__ == "__main__":
    main()
