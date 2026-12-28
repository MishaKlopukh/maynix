# MAYNIX 1.0 — Modular Separate-Compilation, Linker & Self-Hosting Makefile
# Compiles each kernel/driver/libc/user/toolchain .c file independently into
# MOBJ v2 (.mo) relocatable objects and links them with `maynix_ld`.
# Self-compiles `maynix_cc.c`, `maynix_as.c`, and `maynix_ld.c` natively for
# MAYN64 & MAYN32 and packs them onto the bootable disk image for on-chip use!

MAYN_ROOT ?= ..
SHELL := /bin/bash
.SHELLFLAGS := -o pipefail -c
MAYN_BUILD := $(MAYN_ROOT)/build
BUILD := build
OBJ   := $(BUILD)/obj

HOST_CC  := cc -O3 -Wall -Wextra -Werror
CC_MAYN  := $(BUILD)/maynix_cc
AS_MAYN  := $(BUILD)/maynix_as
LD_MAYN  := $(BUILD)/maynix_ld
EMU64    := $(MAYN_BUILD)/mayn_soc_emu
EMU32    := $(MAYN_BUILD)/mayn32_soc_emu
RTL32    := $(MAYN_BUILD)/mayn32_mp_rtl
RTL64    := $(MAYN_BUILD)/mayn64_mp_rtl

# All 21 C translation units (+ crt0.masm = 22 .mo objects linked by maynix_ld)
C_MODS := \
    libc/string.c \
    libc/syscalls.c \
    kernel/kmem.c \
    kernel/vmm.c \
    kernel/res.c \
    kernel/fs.c \
    kernel/io.c \
    kernel/proc.c \
    kernel/syscall.c \
    kernel/main.c \
    drivers/dma.c \
    drivers/math_hw.c \
    drivers/fb.c \
    drivers/smp.c \
    toolchain/dis.c \
    user/bins.c \
    user/vi.c \
    user/coreutils.c \
    user/wm.c \
    user/sh.c

OBJS64 := $(OBJ)/crt0.64.mo $(patsubst %.c,$(OBJ)/%.64.mo,$(C_MODS))
OBJS32 := $(OBJ)/crt0.32.mo $(patsubst %.c,$(OBJ)/%.32.mo,$(C_MODS))

.PHONY: all clean run run32 run-gui run-wm test test-apps test-emu test-rtl

all: $(LD_MAYN) \
     $(BUILD)/cc_native64.bin $(BUILD)/cc_native32.bin \
     $(BUILD)/as_native64.bin $(BUILD)/as_native32.bin \
     $(BUILD)/ld_native64.bin $(BUILD)/ld_native32.bin \
     $(BUILD)/maynix64.img $(BUILD)/maynix32.img \
     $(BUILD)/stage1_64.bin $(BUILD)/stage1_32.bin

$(BUILD) $(OBJ):
	mkdir -p $(BUILD) $(OBJ)/libc $(OBJ)/kernel $(OBJ)/drivers $(OBJ)/toolchain $(OBJ)/user $(OBJ)/apps

$(BUILD)/mkdisk: tools/mkdisk.c | $(BUILD)
	$(HOST_CC) -o $@ $<

$(LD_MAYN): tools/maynix_ld.c | $(BUILD)
	$(HOST_CC) -o $@ $<

$(CC_MAYN): toolchain/maynix_cc.c | $(BUILD)
	$(HOST_CC) -o $@ $<

$(AS_MAYN): toolchain/maynix_as.c | $(BUILD)
	$(HOST_CC) -o $@ $<

# Native Self-Hosted Compiler, Assembler & Linker Binaries (MAYN64 & MAYN32)
$(BUILD)/cc_native64.masm: toolchain/maynix_cc.c include/libc/selfhost.h $(CC_MAYN) | $(BUILD)
	$(CC_MAYN) -O2 -D__MAYN64__=1 --soc $(CURDIR)/include/maynix/soc.masm -o $@ toolchain/maynix_cc.c

$(BUILD)/cc_native32.masm: toolchain/maynix_cc.c include/libc/selfhost.h $(CC_MAYN) | $(BUILD)
	$(CC_MAYN) -O2 -D__MAYN32__=1 --soc $(CURDIR)/include/maynix/soc.masm -o $@ toolchain/maynix_cc.c

$(BUILD)/cc_native64.bin: $(BUILD)/cc_native64.masm $(AS_MAYN)
	$(AS_MAYN) -O2 -o $@ $<

$(BUILD)/cc_native32.bin: $(BUILD)/cc_native32.masm $(AS_MAYN)
	$(AS_MAYN) -32 -O2 -o $@ $<

$(BUILD)/as_native64.masm: toolchain/maynix_as.c include/libc/selfhost.h $(CC_MAYN) | $(BUILD)
	$(CC_MAYN) -O2 -D__MAYN64__=1 --soc $(CURDIR)/include/maynix/soc.masm -o $@ toolchain/maynix_as.c

$(BUILD)/as_native32.masm: toolchain/maynix_as.c include/libc/selfhost.h $(CC_MAYN) | $(BUILD)
	$(CC_MAYN) -O2 -D__MAYN32__=1 --soc $(CURDIR)/include/maynix/soc.masm -o $@ toolchain/maynix_as.c

$(BUILD)/as_native64.bin: $(BUILD)/as_native64.masm $(AS_MAYN)
	$(AS_MAYN) -O2 -o $@ $<

$(BUILD)/as_native32.bin: $(BUILD)/as_native32.masm $(AS_MAYN)
	$(AS_MAYN) -32 -O2 -o $@ $<

$(BUILD)/ld_native64.masm: tools/maynix_ld.c include/libc/selfhost.h $(CC_MAYN) | $(BUILD)
	$(CC_MAYN) -O2 -D__MAYN64__=1 --soc $(CURDIR)/include/maynix/soc.masm -o $@ tools/maynix_ld.c

$(BUILD)/ld_native32.masm: tools/maynix_ld.c include/libc/selfhost.h $(CC_MAYN) | $(BUILD)
	$(CC_MAYN) -O2 -D__MAYN32__=1 --soc $(CURDIR)/include/maynix/soc.masm -o $@ tools/maynix_ld.c

$(BUILD)/ld_native64.bin: $(BUILD)/ld_native64.masm $(AS_MAYN)
	$(AS_MAYN) -O2 -o $@ $<

$(BUILD)/ld_native32.bin: $(BUILD)/ld_native32.masm $(AS_MAYN)
	$(AS_MAYN) -32 -O2 -o $@ $<

# Stage-1 & Stage-2 Bootloaders
$(BUILD)/stage1_64.bin: boot/stage1_64.masm $(AS_MAYN) | $(BUILD)
	$(AS_MAYN) -o $@ boot/stage1_64.masm

$(BUILD)/stage1_32.bin: boot/stage1_32.masm $(AS_MAYN) | $(BUILD)
	$(AS_MAYN) -32 -o $@ boot/stage1_32.masm

$(BUILD)/stage2_64.masm: boot/stage2.c include/maynix/hw.h $(CC_MAYN) | $(BUILD)
	$(CC_MAYN) -O2 -D__MAYN64__=1 --org 0xF800 --sp 0xFFE0 --soc ../include/maynix/soc.masm -o $@ boot/stage2.c

$(BUILD)/stage2_32.masm: boot/stage2.c include/maynix/hw.h $(CC_MAYN) | $(BUILD)
	$(CC_MAYN) -O2 -D__MAYN32__=1 --org 0xF800 --sp 0xFFE0 --soc ../include/maynix/soc.masm -o $@ boot/stage2.c

$(BUILD)/stage2_64.bin: $(BUILD)/stage2_64.masm $(AS_MAYN)
	$(AS_MAYN) -O2 -o $@ $(BUILD)/stage2_64.masm

$(BUILD)/stage2_32.bin: $(BUILD)/stage2_32.masm $(AS_MAYN)
	$(AS_MAYN) -32 -O2 -o $@ $(BUILD)/stage2_32.masm

# Separate Compilation Rules: .c -> .masm -> .64.mo / .32.mo
$(OBJ)/crt0.64.mo: kernel/crt0.masm $(AS_MAYN) | $(OBJ)
	$(AS_MAYN) -c -O2 -o $@ kernel/crt0.masm

$(OBJ)/crt0.32.mo: kernel/crt0.masm $(AS_MAYN) | $(OBJ)
	$(AS_MAYN) -32 -c -O2 -o $@ kernel/crt0.masm

HDRS := $(wildcard include/maynix/*.h include/libc/*.h kernel/*.h drivers/*.h toolchain/*.h user/*.h)

$(OBJ)/%.64.masm: %.c $(HDRS) $(CC_MAYN) | $(OBJ)
	@mkdir -p $(dir $@)
	$(CC_MAYN) -c -O2 -D__MAYN64__=1 --soc $(CURDIR)/include/maynix/soc.masm -o $@ $<

$(OBJ)/%.32.masm: %.c $(HDRS) $(CC_MAYN) | $(OBJ)
	@mkdir -p $(dir $@)
	$(CC_MAYN) -c -O2 -D__MAYN32__=1 --soc $(CURDIR)/include/maynix/soc.masm -o $@ $<

$(OBJ)/%.64.mo: $(OBJ)/%.64.masm $(AS_MAYN)
	$(AS_MAYN) -c -O2 -o $@ $<

$(OBJ)/%.32.mo: $(OBJ)/%.32.masm $(AS_MAYN)
	$(AS_MAYN) -32 -c -O2 -o $@ $<

# Link all 22 relocatable MOBJ objects with maynix_ld!
$(BUILD)/maynix64.bin: $(OBJS64) $(LD_MAYN)
	$(LD_MAYN) -64 --org 0x40 --entry _start -s $(BUILD)/maynix64.sym -o $@ $(OBJS64)

$(BUILD)/maynix32.bin: $(OBJS32) $(LD_MAYN)
	$(LD_MAYN) -32 --org 0x40 --entry _start -s $(BUILD)/maynix32.sym -o $@ $(OBJS32)

# Standalone MEX2 Graphical Apps, Desktop Environment & Games (linked at 0x60000 SHRAM, packed into /bin/*)
GAMES := flappy snake mines solitaire spider term calc edit files sysmon mde cc as ld
GAMES64 := $(patsubst %,$(BUILD)/game_%64.mexe,$(GAMES))
GAMES32 := $(patsubst %,$(BUILD)/game_%32.mexe,$(GAMES))

# Full MAYNIX source, header & manual tree packed into MFS3 (/src/*, /include/*, /usr/man/*)
SRC_DIRS := apps boot drivers kernel libc toolchain tools user
SRC_FILES := $(foreach d,$(SRC_DIRS),$(wildcard $(d)/*.c $(d)/*.h $(d)/*.masm))
INC_FILES := $(wildcard include/libc/*.h include/maynix/*.h include/maynix/*.masm)
MAN_FILES := $(wildcard man/man1/* man/man2/* man/man3/* man/man4/* man/man5/* man/man6/* man/man8/*)
MKDISK_SRCS := $(foreach f,$(SRC_FILES),-f /src/$(f)=$(f)) $(foreach f,$(INC_FILES),-f /$(f)=$(f)) $(foreach f,$(MAN_FILES),-f /usr/$(f)=$(f))

$(BUILD)/game_cc64.mexe: toolchain/maynix_cc.c include/libc/selfhost.h $(CC_MAYN) $(AS_MAYN) $(LD_MAYN) | $(OBJ)
	$(CC_MAYN) --mexe -O2 -D__MAYN64__=1 -D__MAYN_MEX2__=1 --soc $(CURDIR)/include/maynix/soc.masm -o $(OBJ)/apps/cc.64.masm $<
	$(AS_MAYN) --wide-relocs -c -O2 -o $(OBJ)/apps/cc.64.mo $(OBJ)/apps/cc.64.masm
	$(LD_MAYN) -64 -f mexe --org 0x6000000000000 --entry _mexe_entry -o $@ $(OBJ)/apps/cc.64.mo

$(BUILD)/game_cc32.mexe: toolchain/maynix_cc.c include/libc/selfhost.h $(CC_MAYN) $(AS_MAYN) $(LD_MAYN) | $(OBJ)
	$(CC_MAYN) --mexe -O2 -D__MAYN32__=1 -D__MAYN_MEX2__=1 --soc $(CURDIR)/include/maynix/soc.masm -o $(OBJ)/apps/cc.32.masm $<
	$(AS_MAYN) -32 -c -O2 -o $(OBJ)/apps/cc.32.mo $(OBJ)/apps/cc.32.masm
	$(LD_MAYN) -32 -f mexe --org 0x600000 --entry _mexe_entry -o $@ $(OBJ)/apps/cc.32.mo

$(BUILD)/game_as64.mexe: toolchain/maynix_as.c include/libc/selfhost.h $(CC_MAYN) $(AS_MAYN) $(LD_MAYN) | $(OBJ)
	$(CC_MAYN) --mexe -O2 -D__MAYN64__=1 -D__MAYN_MEX2__=1 --soc $(CURDIR)/include/maynix/soc.masm -o $(OBJ)/apps/as.64.masm $<
	$(AS_MAYN) --wide-relocs -c -O2 -o $(OBJ)/apps/as.64.mo $(OBJ)/apps/as.64.masm
	$(LD_MAYN) -64 -f mexe --org 0x6000000000000 --entry _mexe_entry -o $@ $(OBJ)/apps/as.64.mo

$(BUILD)/game_as32.mexe: toolchain/maynix_as.c include/libc/selfhost.h $(CC_MAYN) $(AS_MAYN) $(LD_MAYN) | $(OBJ)
	$(CC_MAYN) --mexe -O2 -D__MAYN32__=1 -D__MAYN_MEX2__=1 --soc $(CURDIR)/include/maynix/soc.masm -o $(OBJ)/apps/as.32.masm $<
	$(AS_MAYN) -32 -c -O2 -o $(OBJ)/apps/as.32.mo $(OBJ)/apps/as.32.masm
	$(LD_MAYN) -32 -f mexe --org 0x600000 --entry _mexe_entry -o $@ $(OBJ)/apps/as.32.mo

$(BUILD)/game_ld64.mexe: tools/maynix_ld.c include/libc/selfhost.h $(CC_MAYN) $(AS_MAYN) $(LD_MAYN) | $(OBJ)
	$(CC_MAYN) --mexe -O2 -D__MAYN64__=1 -D__MAYN_MEX2__=1 --soc $(CURDIR)/include/maynix/soc.masm -o $(OBJ)/apps/ld.64.masm $<
	$(AS_MAYN) --wide-relocs -c -O2 -o $(OBJ)/apps/ld.64.mo $(OBJ)/apps/ld.64.masm
	$(LD_MAYN) -64 -f mexe --org 0x6000000000000 --entry _mexe_entry -o $@ $(OBJ)/apps/ld.64.mo

$(BUILD)/game_ld32.mexe: tools/maynix_ld.c include/libc/selfhost.h $(CC_MAYN) $(AS_MAYN) $(LD_MAYN) | $(OBJ)
	$(CC_MAYN) --mexe -O2 -D__MAYN32__=1 -D__MAYN_MEX2__=1 --soc $(CURDIR)/include/maynix/soc.masm -o $(OBJ)/apps/ld.32.masm $<
	$(AS_MAYN) -32 -c -O2 -o $(OBJ)/apps/ld.32.mo $(OBJ)/apps/ld.32.masm
	$(LD_MAYN) -32 -f mexe --org 0x600000 --entry _mexe_entry -o $@ $(OBJ)/apps/ld.32.mo

$(BUILD)/game_%64.mexe: apps/%.c include/libc/gfx.h include/libc/wm.h $(CC_MAYN) $(AS_MAYN) $(LD_MAYN) | $(OBJ)
	$(CC_MAYN) --mexe -O2 -D__MAYN64__=1 --soc $(CURDIR)/include/maynix/soc.masm -o $(OBJ)/apps/$*.64.masm $<
	$(AS_MAYN) --wide-relocs -c -O2 -o $(OBJ)/apps/$*.64.mo $(OBJ)/apps/$*.64.masm
	$(LD_MAYN) -64 -f mexe --org 0x6000000000000 --entry _mexe_entry -o $@ $(OBJ)/apps/$*.64.mo

$(BUILD)/game_%32.mexe: apps/%.c include/libc/gfx.h include/libc/wm.h $(CC_MAYN) $(AS_MAYN) $(LD_MAYN) | $(OBJ)
	$(CC_MAYN) --mexe -O2 -D__MAYN32__=1 --soc $(CURDIR)/include/maynix/soc.masm -o $(OBJ)/apps/$*.32.masm $<
	$(AS_MAYN) -32 -c -O2 -o $(OBJ)/apps/$*.32.mo $(OBJ)/apps/$*.32.masm
	$(LD_MAYN) -32 -f mexe --org 0x600000 --entry _mexe_entry -o $@ $(OBJ)/apps/$*.32.mo

# Bootable 2-Stage Disk Images (Stage-2 + Single-Image SMP Kernel + Self-Hosted CC/AS/LD + MFS3 + /bin Games + All Sources/Headers)
$(BUILD)/maynix64.img: $(BUILD)/mkdisk $(BUILD)/stage2_64.bin $(BUILD)/maynix64.bin $(BUILD)/cc_native64.bin $(BUILD)/as_native64.bin $(BUILD)/ld_native64.bin $(GAMES64) $(SRC_FILES) $(INC_FILES) $(MAN_FILES)
	$(BUILD)/mkdisk -64 -s2 $(BUILD)/stage2_64.bin -k $(BUILD)/maynix64.bin -cc $(BUILD)/cc_native64.bin -as $(BUILD)/as_native64.bin -ld $(BUILD)/ld_native64.bin \
		$(foreach g,$(GAMES),-b $(g)=$(BUILD)/game_$(g)64.mexe) \
		$(MKDISK_SRCS) -o $@

$(BUILD)/maynix32.img: $(BUILD)/mkdisk $(BUILD)/stage2_32.bin $(BUILD)/maynix32.bin $(BUILD)/cc_native32.bin $(BUILD)/as_native32.bin $(BUILD)/ld_native32.bin $(GAMES32) $(SRC_FILES) $(INC_FILES) $(MAN_FILES)
	$(BUILD)/mkdisk -32 -s2 $(BUILD)/stage2_32.bin -k $(BUILD)/maynix32.bin -cc $(BUILD)/cc_native32.bin -as $(BUILD)/as_native32.bin -ld $(BUILD)/ld_native32.bin \
		$(foreach g,$(GAMES),-b $(g)=$(BUILD)/game_$(g)32.mexe) \
		$(MKDISK_SRCS) -o $@

run: all
	$(EMU64) -n 4 -s 16777216 -B $(BUILD)/maynix64.img -c 0:$(BUILD)/stage1_64.bin

run32: all
	$(EMU32) -n 4 -s 2097152 -B $(BUILD)/maynix32.img -c 0:$(BUILD)/stage1_32.bin

run-gui: all
	printf 'wm -i\nhalt\n' | $(EMU64) -n 4 -s 16777216 -G -B $(BUILD)/maynix64.img -c 0:$(BUILD)/stage1_64.bin

run-wm: run-gui

test-apps: $(CC_MAYN) $(AS_MAYN) $(LD_MAYN) | $(OBJ)
	@echo "=== Host Cross-Compilation of Userspace MEXE Apps (maynix_cc --mexe -> maynix_as -c -> maynix_ld -f mexe) ==="
	@for app in hello fib opt bank; do \
		$(CC_MAYN) --mexe -O2 --soc $(CURDIR)/include/maynix/soc.masm -o $(OBJ)/apps/$$app.masm apps/$$app.c; \
		$(AS_MAYN) --wide-relocs -c -O2 -o $(OBJ)/apps/$$app.64.mo $(OBJ)/apps/$$app.masm; \
		$(LD_MAYN) -64 -f mexe --org 0 --entry _mexe_entry -o $(BUILD)/app_$${app}64.mexe $(OBJ)/apps/$$app.64.mo; \
		$(AS_MAYN) -32 -c -O2 -o $(OBJ)/apps/$$app.32.mo $(OBJ)/apps/$$app.masm; \
		$(LD_MAYN) -32 -f mexe --org 0 --entry _mexe_entry -o $(BUILD)/app_$${app}32.mexe $(OBJ)/apps/$$app.32.mo; \
	done

test-emu: all
	@cp $(BUILD)/maynix64.img $(BUILD)/test64.img
	@cp $(BUILD)/maynix32.img $(BUILD)/test32.img
	@echo "=== MAYNIX 1.0 (64b, 22 linked .mo + Self-Hosted CC/AS/LD + /bin Tools + vi + 640x480 WM) ==="
	@printf 'uname\ndmesg\ndf\ncores\nls /bin\nstat /etc/wm.conf\nhexdump /etc/hostname\nvi /tmp/note.txt\niMAYNIX vi works!\033:wq\ncat /tmp/note.txt\ncd /src\ncc hello.c -o /bin/hello\ncc fib.c -o /bin/fib\ncc -O0 opt.c -o /bin/opt0\ncc -O2 opt.c -o /bin/opt2\ncc bank.c -o /bin/bank\ncc full_c.c -o /bin/full_c\ncc bigfs.c -o /bin/bigfs\ncc -c hello.c -o /tmp/h.mo\nld /tmp/h.mo -o /bin/hld\nas add.s -o /bin/add\ndis /bin/add\nhello | wc\nfib &\nopt2 &\nwait\nopt0\nbank\nfull_c\nbigfs\nstat /tmp/big.dat\nhld\nadd\necho $$?\nsmpbench\ncores\nhwbench\nwm\npreempt\nps\ndf\nsync\nhalt\n' | $(EMU64) -n 4 --max-cycles 500000000 -s 16777216 -B $(BUILD)/test64.img --fb-out $(BUILD)/maynix_wm64.ppm -c 0:$(BUILD)/stage1_64.bin | tee $(BUILD)/emu64-test.log
	@grep -q 'MAYNIX halted' $(BUILD)/emu64-test.log
	@! grep -E 'exec:|command not found|\[fault\]|FAIL' $(BUILD)/emu64-test.log
	@echo "=== MAYNIX 1.0 (64b) 2-Stage Reboot Persistence (Auto-Mounted MFS3!) ==="
	@printf 'lshw\nschedtest\nenv\necho $$PATH\necho $$INCLUDE_DIRS\nexport FOO=maynix_env\necho $$FOO\nunset FOO\nexport PATH=/bin:/tmp\nwm &\nwait\nps\ndf\nman -l\nman ls\nman mde\nman 5 mde.conf\nman 3 stdlib\nman 3 wm\nman -k undo\nls /include/libc\nls /src/kernel\nstat /src/toolchain/maynix_cc.c\nhead /src/apps/spider.c\ncat /tmp/note.txt\nstat /tmp/big.dat\nhello\nfib\nopt2\nbank\nfull_c\nbigfs\nflappy -d\nsnake -d\nmines -d\nsolitaire -d\nspider -d\nterm -d\ncalc -d\nedit -d\nfiles -d\nsysmon -d\nmde -d\nhalt\n' | $(EMU64) -n 4 --max-cycles 500000000 -s 16777216 -B $(BUILD)/test64.img --fb-out $(BUILD)/maynix_mde64.ppm -c 0:$(BUILD)/stage1_64.bin | tee $(BUILD)/emu64-test.log
	@grep -q 'MAYNIX halted' $(BUILD)/emu64-test.log
	@! grep -E 'exec:|command not found|\[fault\]|FAIL' $(BUILD)/emu64-test.log
	@echo "=== MAYNIX 1.0 (32b, 22 linked .mo + Self-Hosted CC/AS/LD) 2-Stage Boot ==="
	@printf 'uname\ndmesg\ncc /src/fib.c -o /bin/fib\ncc -O0 /src/opt.c -o /bin/opt0\ncc -O2 /src/opt.c -o /bin/opt2\ncc /src/bank.c -o /bin/bank\ncc /src/full_c.c -o /bin/full_c\nas /src/add.s -o /bin/add\nfib\nopt2\nbank\nfull_c\nadd\necho $$?\nsmpbench\nhwbench\npreempt\nhalt\n' | $(EMU32) -n 4 --max-cycles 500000000 -s 2097152 -B $(BUILD)/test32.img -c 0:$(BUILD)/stage1_32.bin | tee $(BUILD)/emu32-test.log

	@grep -q 'MAYNIX halted' $(BUILD)/emu32-test.log
	@! grep -E 'exec:|command not found|\[fault\]|FAIL' $(BUILD)/emu32-test.log

test-rtl: all
	@echo "=== MAYNIX 1.0 (32b, True Single-Image SMP + Self-Hosted CC/AS) on 4-Core Verilator RTL ==="
	@cd $(MAYN_ROOT) && printf 'uname\nsmpbench\ncores\nhwbench\nhalt\n' | build/mayn32_mp_rtl -v -c 0:maynix/build/maynix32.bin -c 1:maynix/build/maynix32.bin -c 2:maynix/build/maynix32.bin -c 3:maynix/build/maynix32.bin | tee maynix/build/rtl32-test.log
	@grep -q 'SMP parallel tasks (6 C jobs): sum=91 core_mask=14' $(BUILD)/rtl32-test.log
	@grep -q 'DMA bank-copy (64w): OK' $(BUILD)/rtl32-test.log
	@grep -q 'MAYNIX halted' $(BUILD)/rtl32-test.log
	@! grep -E 'OFFLINE|FAIL|command not found' $(BUILD)/rtl32-test.log
	@echo "=== MAYNIX 1.0 (64b, True Single-Image SMP + Self-Hosted CC/AS) on 4-Core Verilator RTL ==="
	@cd $(MAYN_ROOT) && printf 'uname\nsmpbench\ncores\nhwbench\nhalt\n' | build/mayn64_mp_rtl -v -c 0:maynix/build/maynix64.bin -c 1:maynix/build/maynix64.bin -c 2:maynix/build/maynix64.bin -c 3:maynix/build/maynix64.bin | tee maynix/build/rtl64-test.log
	@grep -q 'SMP parallel tasks (6 C jobs): sum=91 core_mask=14' $(BUILD)/rtl64-test.log
	@grep -q 'DMA bank-copy (64w): OK' $(BUILD)/rtl64-test.log
	@grep -q 'MAYNIX halted' $(BUILD)/rtl64-test.log
	@! grep -E 'OFFLINE|FAIL|command not found' $(BUILD)/rtl64-test.log

test: test-apps test-emu test-rtl

clean:
	rm -rf $(BUILD)
