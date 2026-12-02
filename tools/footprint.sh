#!/usr/bin/env bash
# Flash/RAM footprint. Sizes come from the LINKED demo image (after
# --gc-sections), attributed per source file through the linker map, so dead
# code that was discarded does not count.
set -eu
SIZE=${SIZE:-arm-none-eabi-size}
NM=${NM:-arm-none-eabi-nm}
B=build
ELF=$B/demo.elf

echo "== whole images (text = flash code+rodata, data = flash+RAM, bss = RAM) =="
$SIZE $B/demo.elf $B/test_uart.elf | sed 's/^/  /'

echo
echo "== demo.elf by component (bytes kept after gc-sections) =="
python3 - "$B/demo.map" <<'EOF'
import re, sys
groups = {
    "kernel (sched.c)": ["kernel/sched.o"],
    "port: C (port.c)": ["port/cm3/port.o"],
    "port: asm (context.S)": ["port/cm3/context.o"],
    "uart driver": ["drivers/uart_stellaris.o"],
    "kprintf + mem*": ["kernel/kprintf.o"],
    "startup + vectors": ["port/cm3/startup.o"],
    "demo app": ["app/demo.o"],
    "libgcc": ["libgcc.a"],
}
flash = {g: 0 for g in groups}; ram = {g: 0 for g in groups}
sec_re = re.compile(r"^ (\.\S+)\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+(\S+)")
pending = None
lines = open(sys.argv[1]).read().split("Linker script and memory map", 1)[1].splitlines(True)
for line in lines:
    m = sec_re.match(line)
    if not m:
        m2 = re.match(r"^ (\.\S+)$", line.rstrip())
        if m2:
            pending = m2.group(1); continue
        m3 = re.match(r"^\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+(\S+\.(?:o|a\(.*\)))$", line.rstrip())
        if pending and m3:
            sec, size, obj = pending, int(m3.group(2), 16), m3.group(3)
        else:
            pending = None; continue
        pending = None
    else:
        sec, size, obj = m.group(1), int(m.group(3), 16), m.group(4)
    if ".str1." in sec:          # merged string literals: shared, counted below
        continue
    if size == 0 or sec.startswith(".debug") or sec.startswith(".comment") or sec.startswith(".ARM.attr"):
        continue
    for g, pats in groups.items():
        if any(p in obj for p in pats):
            if sec.startswith((".text", ".rodata", ".vectors")):
                flash[g] += size
            elif sec.startswith(".data"):
                flash[g] += size; ram[g] += size
            elif sec.startswith((".bss", "COMMON")):
                ram[g] += size
            break
print(f"  {'component':26} {'flash':>7} {'ram':>7}")
for g in groups:
    print(f"  {g:26} {flash[g]:7} {ram[g]:7}")
kf = flash['kernel (sched.c)'] + flash['port: C (port.c)'] + flash['port: asm (context.S)']
kr = ram['kernel (sched.c)'] + ram['port: C (port.c)'] + ram['port: asm (context.S)']
import subprocess
text = int(subprocess.run(["arm-none-eabi-size", "build/demo.elf"], capture_output=True,
                          text=True).stdout.splitlines()[1].split()[0])
print(f"  {'merged string literals':26} {text - sum(flash.values()):7} {0:7}   (all files, deduplicated by the linker)")
print(f"  {'KERNEL TOTAL (sched+port)':26} {kf:7} {kr:7}   (kernel RAM includes the 256 B idle stack + TCB)")
EOF

echo
echo "== per-task RAM cost =="
tcb=$($NM -S --size-sort $ELF | awk '$4=="tshell"{print strtonum("0x"$2)}')
echo "  k_task_t (TCB)              ${tcb} bytes"
echo "  saved context on its stack  64 bytes (8 words hardware frame + 8 words R4-R11)"
echo "  minimum stack (K_MIN_STACK_WORDS=32)  128 bytes"
