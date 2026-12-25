# MAYNIX 1.0 — Standalone Build, Bootable Disk & Verification Makefile
# Override MAYN_ROOT if building outside the parent mayn2 workspace.

MAYN_ROOT ?= ..
MAYN_BUILD := $(MAYN_ROOT)/build
BUILD := build

HOST_CC  := cc -O3 -Wall -Wextra -Werror
CC_MAYN  := $(BUILD)/maynix_cc
AS_MAYN  := $(BUILD)/maynix_as
EMU64    := $(MAYN_BUILD)/mayn_soc_emu
EMU32    := $(MAYN_BUILD)/mayn32_soc_emu
RTL32    := $(MAYN_BUILD)/mayn32_mp_rtl
RTL64    := $(MAYN_BUILD)/mayn64_mp_rtl
WORKER64 := $(MAYN_BUILD)/worker64.bin
WORKER32 := $(MAYN_BUILD)/worker32.bin

SRCS := kernel/main.c \
        include/maynix/hw.h include/maynix/syscall.h include/maynix/exec.h include/libc/string.h \
        kernel/kmem.h kernel/vmm.h kernel/res.h kernel/fs.h kernel/io.h kernel/proc.h kernel/syscall.h \
        drivers/dma.h drivers/math_hw.h drivers/fb.h drivers/smp.h \
        toolchain/cc.h toolchain/as.h toolchain/dis.h \
        user/coreutils.h user/wm.h user/sh.h

.PHONY: all clean run run32 test test-emu test-rtl

all: $(BUILD)/maynix_ld $(BUILD)/maynix64.img $(BUILD)/maynix32.img $(BUILD)/stage1_64.bin $(BUILD)/stage1_32.bin

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/mkdisk: tools/mkdisk.c | $(BUILD)
	$(HOST_CC) -o $@ $<

$(BUILD)/maynix_ld: tools/maynix_ld.c | $(BUILD)
	$(HOST_CC) -o $@ $<

$(BUILD)/maynix_cc: toolchain/maynix_cc.c | $(BUILD)
	$(HOST_CC) -o $@ $<

$(BUILD)/maynix_as: toolchain/maynix_as.c | $(BUILD)
	$(HOST_CC) -o $@ $<

$(BUILD)/stage1_64.bin: boot/stage1.masm $(BUILD)/maynix_as | $(BUILD)
	$(AS_MAYN) -o $@ boot/stage1.masm

$(BUILD)/stage1_32.bin: boot/stage1.masm $(BUILD)/maynix_as | $(BUILD)
	$(AS_MAYN) -32 -o $@ boot/stage1.masm

$(BUILD)/stage2.masm: boot/stage2.c include/maynix/hw.h $(BUILD)/maynix_cc | $(BUILD)
	$(CC_MAYN) -O2 --org 0xE000 --sp 0xFC00 --soc ../include/maynix/soc.masm -o $@ boot/stage2.c

$(BUILD)/stage2_64.bin: $(BUILD)/stage2.masm $(BUILD)/maynix_as
	$(AS_MAYN) -O2 -o $@ $(BUILD)/stage2.masm

$(BUILD)/stage2_32.bin: $(BUILD)/stage2.masm $(BUILD)/maynix_as
	$(AS_MAYN) -32 -O2 -o $@ $(BUILD)/stage2.masm

$(BUILD)/maynix.masm: $(SRCS) $(BUILD)/maynix_cc | $(BUILD)
	$(CC_MAYN) -O2 --soc ../include/maynix/soc.masm -o $@ kernel/main.c

$(BUILD)/maynix64.bin: $(BUILD)/maynix.masm $(BUILD)/maynix_as
	$(AS_MAYN) -O2 -o $@ $(BUILD)/maynix.masm

$(BUILD)/maynix32.bin: $(BUILD)/maynix.masm $(BUILD)/maynix_as
	$(AS_MAYN) -32 -O2 -o $@ $(BUILD)/maynix.masm

$(BUILD)/maynix64.img: $(BUILD)/mkdisk $(BUILD)/stage2_64.bin $(BUILD)/maynix64.bin
	$(BUILD)/mkdisk -64 -s2 $(BUILD)/stage2_64.bin -k $(BUILD)/maynix64.bin -o $@

$(BUILD)/maynix32.img: $(BUILD)/mkdisk $(BUILD)/stage2_32.bin $(BUILD)/maynix32.bin
	$(BUILD)/mkdisk -32 -s2 $(BUILD)/stage2_32.bin -k $(BUILD)/maynix32.bin -o $@

run: all
	$(EMU64) -n 4 -B $(BUILD)/maynix64.img -c 0:$(BUILD)/stage1_64.bin -c 1:$(WORKER64) -c 2:$(WORKER64) -c 3:$(WORKER64)

run32: all
	$(EMU32) -n 4 -B $(BUILD)/maynix32.img -c 0:$(BUILD)/stage1_32.bin -c 1:$(WORKER32) -c 2:$(WORKER32) -c 3:$(WORKER32)

run-gui: all
	printf 'wm -i\nhalt\n' | $(EMU64) -n 4 -G -B $(BUILD)/maynix64.img -c 0:$(BUILD)/stage1_64.bin -c 1:$(WORKER64) -c 2:$(WORKER64) -c 3:$(WORKER64)

run-wm: run-gui

test-emu: all
	@cp $(BUILD)/maynix64.img $(BUILD)/test64.img
	@cp $(BUILD)/maynix32.img $(BUILD)/test32.img
	@echo "=== MAYNIX 1.0 (64b) 2-Stage Cold Boot + Optimizing CC + Banked VMM + SMP + HW + Preempt ==="
	@printf 'uname\ndmesg\nlsmem\nlstiles\ndf\nfree\ncd /src\ncc hello.c -o /bin/hello\ncc fib.c -o /bin/fib\ncc -O0 opt.c -o /bin/opt0\ncc -O2 opt.c -o /bin/opt2\ncc bank.c -o /bin/bank\ncc full_c.c -o /bin/full_c\nas add.s -o /bin/add\ndis /bin/add\nhello | wc\nfib\nopt0\nopt2\nbank\nfull_c\nadd\necho $$?\nsmpbench\nhwbench\nwm\npreempt\nps\nsync\nhalt\n' | $(EMU64) -n 4 -B $(BUILD)/test64.img --fb-out $(BUILD)/maynix_wm64.ppm -c 0:$(BUILD)/stage1_64.bin -c 1:$(WORKER64) -c 2:$(WORKER64) -c 3:$(WORKER64)
	@echo "=== MAYNIX 1.0 (64b) 2-Stage Reboot Persistence (mount & execute saved MEXE binaries) ==="
	@printf 'mount\nls /bin\nhello\nfib\nopt2\nbank\nfull_c\nhalt\n' | $(EMU64) -n 4 -B $(BUILD)/test64.img -c 0:$(BUILD)/stage1_64.bin -c 1:$(WORKER64) -c 2:$(WORKER64) -c 3:$(WORKER64)
	@echo "=== MAYNIX 1.0 (32b) 2-Stage Cold Boot + Banked VMM + Optimizing CC + SMP + Preempt ==="
	@printf 'uname\ndmesg\ncc /src/fib.c -o /bin/fib\ncc -O0 /src/opt.c -o /bin/opt0\ncc -O2 /src/opt.c -o /bin/opt2\ncc /src/bank.c -o /bin/bank\ncc /src/full_c.c -o /bin/full_c\nas /src/add.s -o /bin/add\nfib\nopt2\nbank\nfull_c\nadd\necho $$?\nsmpbench\nhwbench\npreempt\nhalt\n' | $(EMU32) -n 4 -B $(BUILD)/test32.img -c 0:$(BUILD)/stage1_32.bin -c 1:$(WORKER32) -c 2:$(WORKER32) -c 3:$(WORKER32)

test-rtl: all
	@echo "=== MAYNIX 1.0 (32b) on 4-Core Verilator RTL ==="
	@printf 'uname\ncc /src/fib.c -o /bin/fib\ncc -O2 /src/opt.c -o /bin/opt2\ncc /src/bank.c -o /bin/bank\ncc /src/full_c.c -o /bin/full_c\nfib\nopt2\nbank\nfull_c\nsmpbench\nhwbench\npreempt\nhalt\n' | $(RTL32) -v -c 0:$(BUILD)/maynix32.bin -c 1:$(WORKER32) -c 2:$(WORKER32) -c 3:$(WORKER32)
	@echo "=== MAYNIX 1.0 (64b) on 4-Core Verilator RTL ==="
	@printf 'uname\ncc /src/fib.c -o /bin/fib\ncc -O2 /src/opt.c -o /bin/opt2\ncc /src/bank.c -o /bin/bank\ncc /src/full_c.c -o /bin/full_c\nfib\nopt2\nbank\nfull_c\nsmpbench\nhwbench\npreempt\nhalt\n' | $(RTL64) -v -c 0:$(BUILD)/maynix64.bin -c 1:$(WORKER64) -c 2:$(WORKER64) -c 3:$(WORKER64)

test: test-emu test-rtl

clean:
	rm -rf $(BUILD)
