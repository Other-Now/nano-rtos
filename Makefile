# nano-rtos: Cortex-M3 (QEMU lm3s6965evb) build, host tests, QEMU tests, bench.
CROSS   ?= arm-none-eabi-
CC      := $(CROSS)gcc
SIZE    := $(CROSS)size
OBJDUMP := $(CROSS)objdump
QEMU    ?= qemu-system-arm
HOSTCC  ?= gcc
B       := build

ARCH    := -mcpu=cortex-m3 -mthumb
CFLAGS  := $(ARCH) -Os -g3 -std=c11 -Wall -Wextra -Werror -ffreestanding \
           -ffunction-sections -fdata-sections -Iinclude -Iport/cm3
ASFLAGS := $(ARCH) -g
LDFLAGS := $(ARCH) -nostartfiles -nostdlib -Wl,--gc-sections -T link/lm3s6965.ld
LDLIBS  := -lgcc

KERNEL  := kernel/sched.c port/cm3/port.c port/cm3/context.S
SUPPORT := kernel/kprintf.c drivers/uart_stellaris.c port/cm3/startup.c
CORE    := $(KERNEL) $(SUPPORT)

TESTS   := test_preempt test_rr test_sleep test_regs test_uart test_overflow
IMAGES  := demo bench $(TESTS)

obj = $(patsubst %,$(B)/%.o,$(basename $(1)))

all: $(addprefix $(B)/,$(addsuffix .elf,$(IMAGES)))

$(B)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(B)/%.o: %.S
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) -c $< -o $@

define image
$(B)/$(1).elf: $(call obj,$(CORE) $(2))
	$$(CC) $$(LDFLAGS) $$^ $$(LDLIBS) -Wl,-Map=$(B)/$(1).map -o $$@
endef
$(eval $(call image,demo,app/demo.c))
$(eval $(call image,bench,bench/bench.c))
$(eval $(call image,test_regs,tests/target/test_regs.c tests/target/reg_torture.S))
$(foreach t,$(filter-out test_regs,$(TESTS)),$(eval $(call image,$(t),tests/target/$(t).c)))

$(B)/tests/target/%.o: CFLAGS += -Itests/target

# ---- host unit tests (scheduler logic + ring buffer, no hardware) ----------
HOSTFLAGS := -std=c11 -g -O1 -Wall -Wextra -Werror -fsanitize=address,undefined \
             -fno-omit-frame-pointer -Iinclude -Itests/host
$(B)/host/test_sched: tests/host/test_sched.c kernel/sched.c tests/host/port_impl.h
	@mkdir -p $(dir $@)
	$(HOSTCC) $(HOSTFLAGS) tests/host/test_sched.c kernel/sched.c -o $@
$(B)/host/test_ringbuf: tests/host/test_ringbuf.c include/ringbuf.h
	@mkdir -p $(dir $@)
	$(HOSTCC) $(HOSTFLAGS) tests/host/test_ringbuf.c -o $@

test-host: $(B)/host/test_sched $(B)/host/test_ringbuf
	$(B)/host/test_sched
	$(B)/host/test_ringbuf

test-qemu: all
	QEMU=$(QEMU) tools/run_tests.sh $(TESTS)

test: test-host test-qemu

size: all
	tools/footprint.sh

bench: $(B)/bench.elf
	QEMU=$(QEMU) OBJDUMP=$(OBJDUMP) python3 tools/cycles.py $(B)/bench.elf

run: $(B)/demo.elf
	$(QEMU) -M lm3s6965evb -nographic -kernel $<

clean:
	rm -rf $(B)

.PHONY: all test test-host test-qemu size bench run clean
