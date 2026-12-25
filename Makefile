# MAYNIX — Standalone Build & Verification Makefile
# Override MAYN_ROOT if building outside the parent mayn2 workspace.

MAYN_ROOT ?= ..
MAYN_BUILD := $(MAYN_ROOT)/build
BUILD := build

CC_MAYN := $(MAYN_BUILD)/mayn_cc
AS_MAYN := $(MAYN_BUILD)/mayn_as
EMU64   := $(MAYN_BUILD)/mayn_soc_emu
EMU32   := $(MAYN_BUILD)/mayn32_soc_emu
RTL32   := $(MAYN_BUILD)/mayn32_mp_rtl
RTL64   := $(MAYN_BUILD)/mayn64_mp_rtl
WORKER64 := $(MAYN_BUILD)/worker64.bin
WORKER32 := $(MAYN_BUILD)/worker32.bin

SRCS := kernel/main.c \
        include/maynix/hw.h include/maynix/syscall.h include/maynix/exec.h include/libc/string.h \
        kernel/kmem.h kernel/fs.h kernel/io.h kernel/proc.h kernel/syscall.h \
        toolchain/cc.h toolchain/as.h \
        user/coreutils.h user/sh.h

.PHONY: all clean run run32 test test-emu test-rtl

all: $(BUILD)/maynix64.bin $(BUILD)/maynix32.bin

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/maynix.masm: $(SRCS) | $(BUILD)
	$(CC_MAYN) -O2 -o $@ kernel/main.c

$(BUILD)/maynix64.bin: $(BUILD)/maynix.masm
	$(AS_MAYN) -O2 -o $@ $<

$(BUILD)/maynix32.bin: $(BUILD)/maynix.masm
	$(AS_MAYN) -32 -O2 -o $@ $<

run: $(BUILD)/maynix64.bin
	$(EMU64) -n 4 -B $(BUILD)/maynix_disk64.img -c 0:$(BUILD)/maynix64.bin -c 1:$(WORKER64) -c 2:$(WORKER64) -c 3:$(WORKER64)

run32: $(BUILD)/maynix32.bin
	$(EMU32) -n 4 -B $(BUILD)/maynix_disk32.img -c 0:$(BUILD)/maynix32.bin -c 1:$(WORKER32) -c 2:$(WORKER32) -c 3:$(WORKER32)

test-emu: all
	@rm -f $(BUILD)/test_disk64.img
	@echo "=== MAYNIX 64-bit Self-Hosting + Unix Pipeline + Preemption + Disk Sync ==="
	@printf 'uname\nls /\nls /src\ncd /src\npwd\ncc hello.c -o /bin/hello\ncc sum.c -o /bin/sum\ncc fib.c -o /bin/fib\nas add.s -o /bin/add\nhello\nhello | wc\nsum > /tmp/sum.out\ncat /tmp/sum.out\nfib\nadd\necho $$?\nls /bin | grep h\npreempt\nps\nsync\nhalt\n' | $(EMU64) -n 4 -B $(BUILD)/test_disk64.img -c 0:$(BUILD)/maynix64.bin -c 1:$(WORKER64) -c 2:$(WORKER64) -c 3:$(WORKER64)
	@echo "=== MAYNIX 64-bit Reboot Persistence (mount & run compiled /bin/hello + /bin/fib) ==="
	@printf 'mount\nls /bin\nhello\nfib\ncat /tmp/sum.out\nhalt\n' | $(EMU64) -n 4 -B $(BUILD)/test_disk64.img -c 0:$(BUILD)/maynix64.bin -c 1:$(WORKER64) -c 2:$(WORKER64) -c 3:$(WORKER64)
	@echo "=== MAYNIX 32-bit Self-Hosting + Unix Pipeline + Preemption ==="
	@printf 'uname\ncc /src/hello.c -o /bin/hello\ncc /src/fib.c -o /bin/fib\nas /src/add.s -o /bin/add\nhello | wc\nfib\nadd\necho $$?\npreempt\nhalt\n' | $(EMU32) -n 4 -c 0:$(BUILD)/maynix32.bin -c 1:$(WORKER32) -c 2:$(WORKER32) -c 3:$(WORKER32)

test-rtl: all
	@echo "=== MAYNIX 32-bit on 4-Core Verilator RTL ==="
	@printf 'uname\ncc /src/hello.c -o /bin/hello\ncc /src/fib.c -o /bin/fib\nas /src/add.s -o /bin/add\nhello | wc\nfib\nadd\necho $$?\npreempt\nhalt\n' | $(RTL32) -v -c 0:$(BUILD)/maynix32.bin -c 1:$(WORKER32) -c 2:$(WORKER32) -c 3:$(WORKER32)
	@echo "=== MAYNIX 64-bit on 4-Core Verilator RTL ==="
	@printf 'uname\ncc /src/hello.c -o /bin/hello\ncc /src/fib.c -o /bin/fib\nas /src/add.s -o /bin/add\nhello | wc\nfib\nadd\necho $$?\npreempt\nhalt\n' | $(RTL64) -v -c 0:$(BUILD)/maynix64.bin -c 1:$(WORKER64) -c 2:$(WORKER64) -c 3:$(WORKER64)

test: test-emu test-rtl

clean:
	rm -rf $(BUILD)
