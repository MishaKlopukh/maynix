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
CC_MAYN  := mcc/build/mcc
CC_LEGACY := $(BUILD)/maynix_cc
AS_MAYN  := $(BUILD)/maynix_as
LD_MAYN  := $(BUILD)/maynix_ld
EMU64    := $(MAYN_BUILD)/mayn_soc_emu
EMU32    := $(MAYN_BUILD)/mayn32_soc_emu
EMU64_CFG ?= emu64.conf
EMU32_CFG ?= emu32.conf
RTL32    := $(MAYN_BUILD)/mayn32_mp_rtl
RTL64    := $(MAYN_BUILD)/mayn64_mp_rtl

# Pure kernel + driver translation units (+ crt0.masm = 13 .mo objects linked by maynix_ld)
# Zero userland, zero libc/syscalls.c, zero toolchain, zero wm!
C_MODS := \
    libc/string.c \
    kernel/vmm.c \
    kernel/res.c \
    kernel/fs.c \
    kernel/io.c \
    kernel/proc.c \
    kernel/debug.c \
    kernel/syscall.c \
    kernel/net.c \
    kernel/main.c \
	drivers/spi.c \
	drivers/blk.c \
    drivers/dma.c \
    drivers/math_hw.c \
    drivers/math_soft.c \
    drivers/fb.c \
    drivers/eth.c \
    drivers/smp.c

OBJS64 := $(OBJ)/crt0.64.mo $(patsubst %.c,$(OBJ)/%.64.mo,$(C_MODS))
OBJS32 := $(OBJ)/crt0.32.mo $(patsubst %.c,$(OBJ)/%.32.mo,$(C_MODS))

.PHONY: all clean run run32 run-gui run-gui32 run-wm test test-apps test-emu test-sh test-net test-tls test-rtl test-mdb test-browser test-smallweb

all: $(LD_MAYN) \
     $(BUILD)/maynix64.img $(BUILD)/maynix32.img \
     $(BUILD)/stage1_64.bin $(BUILD)/stage1_32.bin

$(BUILD) $(OBJ):
	mkdir -p $(BUILD) $(OBJ)/libc $(OBJ)/kernel $(OBJ)/drivers $(OBJ)/toolchain $(OBJ)/user $(OBJ)/apps

$(BUILD)/mkdisk: tools/mkdisk.c | $(BUILD)
	$(HOST_CC) -o $@ $<

$(BUILD)/mfs3: tools/mfs3.c | $(BUILD)
	$(HOST_CC) -o $@ $<

$(BUILD)/ssh_provision: tools/ssh_provision.c libc/crypto.c libc/crypto_x25519.h include/libc/crypto.h | $(BUILD)
	$(HOST_CC) -o $@ $<

$(BUILD)/ssh_host: tests/ssh_host.c tests/remote_host.h user/remote.h user/ssh.c user/ssh_transport.h user/ssh_crypto.h libc/crypto.c libc/crypto_x25519.h | $(BUILD)
	$(HOST_CC) -Wno-unused-function -Wno-sign-compare -o $@ $<

$(BUILD)/sshd_host: tests/ssh_host.c tests/remote_host.h user/remote.h user/ssh.c user/ssh_transport.h user/ssh_crypto.h libc/crypto.c libc/crypto_x25519.h | $(BUILD)
	$(HOST_CC) -Wno-unused-function -Wno-sign-compare -DCMD_SSHD=1 -o $@ $<

$(BUILD)/test_ssh_crypto: tests/ssh_crypto_host.c user/ssh_crypto.h libc/crypto.c libc/crypto_x25519.h | $(BUILD)
	$(HOST_CC) -Wno-unused-function -o $@ $<

.PHONY: test-remote-proto test-remote-host test-remote-guest
test-remote-proto: | $(BUILD)
	$(HOST_CC) -o $(BUILD)/test_telnet tests/test_telnet.c
	$(BUILD)/test_telnet
	$(HOST_CC) -Wno-unused-function -Wno-sign-compare -o $(BUILD)/test_ssh_packets tests/ssh_packets.c
	$(BUILD)/test_ssh_packets

test-remote-host: test-remote-proto $(BUILD)/ssh_provision $(BUILD)/ssh_host $(BUILD)/sshd_host $(BUILD)/test_ssh_crypto
	sh tools/test_remote.sh

test-remote-guest: test-remote-proto $(BUILD)/ssh_provision $(BUILD)/sshd_host
	MAYN_ROOT="$(abspath $(MAYN_ROOT))" sh tools/test_remote_guest.sh

# Optional credentials, generated outside the source tree. No default keys.
SSH_DIR ?=
SSH_FILES := $(if $(SSH_DIR),$(wildcard $(SSH_DIR)/ssh.key $(SSH_DIR)/ssh.auth $(SSH_DIR)/ssh.pass $(SSH_DIR)/identity.key))
SSH_PACK := $(foreach f,$(SSH_FILES),-p /etc/$(notdir $(f))=$(f))

.PHONY: remote-config-force
$(BUILD)/ssh-pack.cfg: remote-config-force | $(BUILD)
	@printf '%s\n' '$(SSH_PACK)' > $@.tmp
	@cmp -s $@.tmp $@ || cp $@.tmp $@
	@$(RM) $@.tmp

$(LD_MAYN): toolchain/maynix_ld.c | $(BUILD)
	$(HOST_CC) -o $@ $<

$(CC_LEGACY): toolchain/maynix_cc.c | $(BUILD)
	$(HOST_CC) -o $@ $<

$(CC_MAYN):
	$(MAKE) -C mcc all

$(AS_MAYN): toolchain/maynix_as.c | $(BUILD)
	$(HOST_CC) -o $@ $<

# Stage-1 & Stage-2 Bootloaders
$(BUILD)/stage1_64.bin: boot/stage1_64.masm $(AS_MAYN) | $(BUILD)
	$(AS_MAYN) -o $@ boot/stage1_64.masm

$(BUILD)/stage1_32.bin: boot/stage1_32.masm $(AS_MAYN) | $(BUILD)
	$(AS_MAYN) -32 -o $@ boot/stage1_32.masm

$(BUILD)/stage2_64.bin: boot/stage2.c include/maynix/hw.h include/maynix/hwinfo.h $(CC_MAYN) $(OBJ)/crt0.64.mo $(LD_MAYN) | $(BUILD)
	$(CC_MAYN) -m64 -O2 -c -Iinclude/libc -Iinclude/maynix -o $(OBJ)/stage2.64.mo boot/stage2.c
	$(LD_MAYN) -64 --org 0xFA00 --entry _start -o $@ $(OBJ)/crt0.64.mo $(OBJ)/stage2.64.mo

$(BUILD)/stage2_32.bin: boot/stage2.c include/maynix/hw.h include/maynix/hwinfo.h $(CC_MAYN) $(OBJ)/crt0.32.mo $(LD_MAYN) | $(BUILD)
	$(CC_MAYN) -m32 -O2 -c -Iinclude/libc -Iinclude/maynix -o $(OBJ)/stage2.32.mo boot/stage2.c
	$(LD_MAYN) -32 --org 0xFA00 --entry _start -o $@ $(OBJ)/crt0.32.mo $(OBJ)/stage2.32.mo

# Separate Compilation Rules: .c -> .masm -> .64.mo / .32.mo
$(OBJ)/crt0.64.mo: kernel/crt0.masm $(AS_MAYN) | $(OBJ)
	$(AS_MAYN) -c -O2 -o $@ kernel/crt0.masm

$(OBJ)/crt0.32.mo: kernel/crt0.masm $(AS_MAYN) | $(OBJ)
	$(AS_MAYN) -32 -c -O2 -o $@ kernel/crt0.masm

HDRS := $(wildcard include/maynix/*.h include/libc/*.h kernel/*.h drivers/*.h toolchain/*.h user/*.h)

$(OBJ)/%.64.mo: %.c $(HDRS) $(CC_MAYN) | $(OBJ)
	@mkdir -p $(dir $@)
	$(CC_MAYN) -m64 -O2 -c -Iinclude/libc -Iinclude/maynix -o $@ $<

$(OBJ)/%.32.mo: %.c $(HDRS) $(CC_MAYN) | $(OBJ)
	@mkdir -p $(dir $@)
	$(CC_MAYN) -m32 -O2 -c -Iinclude/libc -Iinclude/maynix -o $@ $<

# Keep the 32-bit kernel below the stage-2 loader's 0xFA00 limit.
# O1 avoids code growth from leaf inlining in this large dispatch unit.
$(OBJ)/kernel/syscall.32.mo: kernel/syscall.c $(HDRS) $(CC_MAYN) | $(OBJ)
	$(CC_MAYN) -m32 -O1 -c -Iinclude/libc -Iinclude/maynix -o $@ $<

$(OBJ)/drivers/math_soft.64.mo: drivers/math_soft.c $(HDRS) $(CC_MAYN) | $(OBJ)
	$(CC_MAYN) -m64 -mfpu=soft -O2 -c -Iinclude/libc -Iinclude/maynix -o $@ $<

$(OBJ)/drivers/math_soft.32.mo: drivers/math_soft.c $(HDRS) $(CC_MAYN) | $(OBJ)
	$(CC_MAYN) -m32 -mfpu=soft -O2 -c -Iinclude/libc -Iinclude/maynix -o $@ $<

# Link all 22 relocatable MOBJ objects with maynix_ld!
$(BUILD)/maynix64.bin: $(OBJS64) $(LD_MAYN)
	$(LD_MAYN) -64 --org 0x0F00 --entry _start -s $(BUILD)/maynix64.sym -o $@ $(OBJS64)

$(BUILD)/maynix32.bin: $(OBJS32) $(LD_MAYN)
	$(LD_MAYN) -32 --org 0x0F00 --entry _start -s $(BUILD)/maynix32.sym -o $@ $(OBJS32)

# Standalone MEX2 Graphical Apps, Desktop Environment, Window Manager, Shell & Games
GAMES := flappy snake mines solitaire spider term calc edit files browser smallweb smallweb-tui sysmon mde wm cc as ld sh
GAMES64 := $(patsubst %,$(BUILD)/game_%64.mexe,$(GAMES))
GAMES32 := $(patsubst %,$(BUILD)/game_%32.mexe,$(GAMES))

# Standalone MEX2 Userspace Coreutils, System Utilities, Benchmarks, vi & dis
BINS_TOOLS := ls cat wc grep head tail cp mv rm mkdir touch stat chmod ln mkfifo fsck hexdump diff sort uniq echo man troff lshw
SYS_TOOLS  := uname dmesg free df lsmem lstiles ps cores preempt hwbench smpbench schedtest kfstest
NET_TOOLS  := ifconfig arp ping nc httpget nettest
ALL_USER_BINS := cryptobench init svc proccheck orphancheck $(BINS_TOOLS) $(SYS_TOOLS) $(NET_TOOLS) telnet telnetd ssh sshd curl vi dis make mdb
BINS64 := $(patsubst %,$(BUILD)/bin_%64.mexe,$(ALL_USER_BINS))
BINS32 := $(patsubst %,$(BUILD)/bin_%32.mexe,$(ALL_USER_BINS))

SH_LIB_PARTS := string env stdio printf format file stdlib heap net
SH_LIB_OBJS64 := $(addprefix $(OBJ)/libc/,$(addsuffix .64.sh.mo,$(SH_LIB_PARTS)))
SH_LIB_OBJS32 := $(addprefix $(OBJ)/libc/,$(addsuffix .32.sh.mo,$(SH_LIB_PARTS)))
SH_LIB_ARGS64 = $(foreach obj,$(SH_LIB_OBJS64),--library $(obj))
SH_LIB_ARGS32 = $(foreach obj,$(SH_LIB_OBJS32),--library $(obj))
$(filter-out $(OBJ)/libc/string.64.sh.mo $(OBJ)/libc/string.32.sh.mo,$(SH_LIB_OBJS64) $(SH_LIB_OBJS32)): libc/syscalls.c

define BIN_RULE
$(BUILD)/bin_$(1)64.mexe: $(2) $$(HDRS) $$(SH_LIB_OBJS64) $$(CC_MAYN) $$(LD_MAYN) | $$(OBJ)
	@mkdir -p $$(OBJ)/bins
	$$(CC_MAYN) -m64 -O2 -c --mexe $(3) -Iinclude/libc -Iinclude/maynix -o $$(OBJ)/bins/$(1).64.mo $(2)
	$$(LD_MAYN) -64 -f mexe --org 0x6000000000000 --entry _mexe_entry -o $$@ $$(OBJ)/bins/$(1).64.mo $$(SH_LIB_ARGS64)

$(BUILD)/bin_$(1)32.mexe: $(2) $$(HDRS) $$(SH_LIB_OBJS32) $$(CC_MAYN) $$(LD_MAYN) | $$(OBJ)
	@mkdir -p $$(OBJ)/bins
	$$(CC_MAYN) -m32 -O2 -c --mexe $(3) -Iinclude/libc -Iinclude/maynix -o $$(OBJ)/bins/$(1).32.mo $(2)
	$$(LD_MAYN) -32 -f mexe --org 0x600000 --entry _mexe_entry -o $$@ $$(OBJ)/bins/$(1).32.mo $$(SH_LIB_ARGS32)
endef

$(foreach t,$(BINS_TOOLS),$(eval $(call BIN_RULE,$(t),user/bins.c,-DCMD_$(shell echo $(t) | tr a-z A-Z)=1)))
$(foreach t,$(SYS_TOOLS),$(eval $(call BIN_RULE,$(t),user/sysutils.c,-DCMD_$(shell echo $(t) | tr a-z A-Z)=1)))
$(foreach t,$(NET_TOOLS),$(eval $(call BIN_RULE,$(t),user/netutils.c,-DCMD_$(shell echo $(t) | tr a-z A-Z)=1)))
$(eval $(call BIN_RULE,init,user/init.c,))
$(eval $(call BIN_RULE,svc,user/svc.c,))
$(eval $(call BIN_RULE,svcfixture,tests/svcfixture.c,))
$(eval $(call BIN_RULE,proccheck,user/proccheck.c,))
$(eval $(call BIN_RULE,orphancheck,user/orphancheck.c,))
$(eval $(call BIN_RULE,curl,user/curl.c,))
$(eval $(call BIN_RULE,cryptobench,user/cryptobench.c,))
$(BUILD)/bin_cryptobench64.mexe $(BUILD)/bin_cryptobench32.mexe: tests/tls_bench_fixture.h tests/x25519_field_vectors.h libc/tls.c libc/crypto.c libc/crypto_x25519.h include/libc/crypto.h
$(eval $(call BIN_RULE,telnet,user/telnet.c,))
$(eval $(call BIN_RULE,telnetd,user/telnet.c,-DCMD_TELNETD=1))
$(eval $(call BIN_RULE,ssh,user/ssh.c,))
$(eval $(call BIN_RULE,sshd,user/ssh.c,-DCMD_SSHD=1))
$(eval $(call BIN_RULE,remotecheck,tests/remotecheck.c,))

$(BUILD)/bin_ssh64.mexe $(BUILD)/bin_ssh32.mexe $(BUILD)/bin_sshd64.mexe $(BUILD)/bin_sshd32.mexe: libc/crypto.c libc/crypto_x25519.h
$(eval $(call BIN_RULE,vi,user/vi.c,))
$(eval $(call BIN_RULE,dis,toolchain/dis.c,))
$(eval $(call BIN_RULE,make,user/make.c,))
$(eval $(call BIN_RULE,mdb,user/mdb.c,))

SH_SRCS := sh/main.c sh/lex.c sh/parse.c sh/expand.c sh/eval.c sh/builtins.c sh/lineedit.c
SH_LIB_SRCS := libc/posix.c
SH_OBJS64 := $(patsubst %.c,$(OBJ)/%.64.sh.mo,$(SH_SRCS) $(SH_LIB_SRCS))
SH_OBJS32 := $(patsubst %.c,$(OBJ)/%.32.sh.mo,$(SH_SRCS) $(SH_LIB_SRCS))

$(OBJ)/%.64.sh.mo: %.c $(HDRS) sh/sh.h $(CC_MAYN) | $(OBJ)
	@mkdir -p $(dir $@)
	$(CC_MAYN) -m64 -O2 -c --mexe -Iinclude/libc -Iinclude/maynix -o $@ $<

$(OBJ)/%.32.sh.mo: %.c $(HDRS) sh/sh.h $(CC_MAYN) | $(OBJ)
	@mkdir -p $(dir $@)
	$(CC_MAYN) -m32 -O2 -c --mexe -Iinclude/libc -Iinclude/maynix -o $@ $<

$(BUILD)/game_sh64.mexe: $(SH_OBJS64) $(SH_LIB_OBJS64) $(LD_MAYN)
	$(LD_MAYN) -64 -f mexe --org 0x6000000000000 --entry _mexe_entry -o $@ $(SH_OBJS64) $(SH_LIB_ARGS64)

$(BUILD)/game_sh32.mexe: $(SH_OBJS32) $(SH_LIB_OBJS32) $(LD_MAYN)
	$(LD_MAYN) -32 -f mexe --org 0x600000 --entry _mexe_entry -o $@ $(SH_OBJS32) $(SH_LIB_ARGS32)

# Full MAYNIX source, header & manual tree packed into MFS3 (/src/*, /include/*, /usr/man/*)
SRC_DIRS := apps boot drivers kernel libc sh toolchain tools user
SRC_FILES := $(foreach d,$(SRC_DIRS),$(wildcard $(d)/*.c $(d)/*.h $(d)/*.masm))
MCC_SRC_FILES := $(wildcard mcc/*.c mcc/*.h)
INC_FILES := $(wildcard include/libc/*.h include/maynix/*.h include/maynix/*.masm)
MAN_FILES := $(wildcard man/man1/* man/man2/* man/man3/* man/man4/* man/man5/* man/man6/* man/man8/*)

# Rootfs population rules
$(BUILD)/rootfs: | $(BUILD)
	mkdir -p $@

$(BUILD)/rootfs/etc: | $(BUILD)/rootfs
	mkdir -p $@

$(BUILD)/rootfs/src: | $(BUILD)/rootfs
	mkdir -p $@

$(BUILD)/rootfs/bin: | $(BUILD)/rootfs
	mkdir -p $@

$(BUILD)/rootfs/sbin: | $(BUILD)/rootfs
	mkdir -p $@

$(BUILD)/rootfs/dev: | $(BUILD)/rootfs
	mkdir -p $@

# Copy binaries to rootfs
$(BUILD)/rootfs/bin/%: $(BUILD)/bin_%64.mexe | $(BUILD)/rootfs/bin
	cp $< $@

$(BUILD)/rootfs/sbin/%: $(BUILD)/bin_%64.mexe | $(BUILD)/rootfs/sbin
	cp $< $@

# Build rootfs directory with all files - Dynamic approach
ROOTFS_FILES := $(shell find rootfs -type f ! -name '.DS_Store')

$(BUILD)/rootfs-built: $(ROOTFS_FILES) | $(BUILD)/rootfs
	# Create basic directory structure
	mkdir -p $(BUILD)/rootfs/etc $(BUILD)/rootfs/src $(BUILD)/rootfs/bin $(BUILD)/rootfs/sbin $(BUILD)/rootfs/dev $(BUILD)/rootfs/tmp $(BUILD)/rootfs/usr
	# Copy existing files from rootfs to build rootfs (no hardcoded content)
	cp -r rootfs/* $(BUILD)/rootfs/
	touch $@

# Build target for bundling all required files in a rootfs directory structure

build/rootfs_mayn64: $(BUILD)/mkdisk $(GAMES64) $(BINS64) $(BUILD)/rootfs-built $(MAN_FILES)
	@mkdir -p build/rootfs_mayn64
	rm -f build/rootfs_mayn64/stage2_64.bin build/rootfs_mayn64/maynix64.bin
	# Copy binaries to rootfs directory structure
	@mkdir -p build/rootfs_mayn64/bin
	@mkdir -p build/rootfs_mayn64/sbin
	@mkdir -p build/rootfs_mayn64/src/maynix
	@mkdir -p build/rootfs_mayn64/etc
	@mkdir -p build/rootfs_mayn64/dev
	@mkdir -p build/rootfs_mayn64/tmp
	@mkdir -p build/rootfs_mayn64/usr
	
	# Copy system tools that should go in sbin (based on typical Unix conventions)
	cp $(BUILD)/bin_init64.mexe build/rootfs_mayn64/sbin/init
	cp $(BUILD)/bin_proccheck64.mexe build/rootfs_mayn64/sbin/proccheck
	cp $(BUILD)/bin_orphancheck64.mexe build/rootfs_mayn64/sbin/orphancheck

	# Copy all other binaries to bin directory with correct names (removing the "bin_" prefix)
	for f in $(BUILD)/bin_*64.mexe; do \
		if [ -f "$$f" ]; then \
			bin_name=$$(basename "$$f" | sed 's/^bin_//; s/64\.mexe$$//'); \
			if [ "$$bin_name" != "init" ] && [ "$$bin_name" != "proccheck" ] && [ "$$bin_name" != "orphancheck" ] && [ "$$bin_name" != "svcfixture" ]; then \
				cp "$$f" "build/rootfs_mayn64/bin/$$bin_name"; \
			fi; \
		fi; \
	done
	
	# Copy games to bin directory  
	rm -f build/rootfs_mayn64/bin/game_*64.mexe
	for f in $(BUILD)/game_*64.mexe; do \
		if [ -f "$$f" ]; then \
			bin_name=$$(basename "$$f" | sed 's/^game_//; s/64\.mexe$$//'); \
			cp "$$f" "build/rootfs_mayn64/bin/$$bin_name"; \
		fi; \
	done
	chmod 755 build/rootfs_mayn64/bin/* build/rootfs_mayn64/sbin/*
	
	# Copy source files to src/maynix preserving directory structure
	@mkdir -p build/rootfs_mayn64/src/maynix/apps
	@mkdir -p build/rootfs_mayn64/src/maynix/boot
	@mkdir -p build/rootfs_mayn64/src/maynix/drivers
	@mkdir -p build/rootfs_mayn64/src/maynix/kernel
	@mkdir -p build/rootfs_mayn64/src/maynix/libc
	@mkdir -p build/rootfs_mayn64/src/maynix/sh
	@mkdir -p build/rootfs_mayn64/src/maynix/toolchain
	@mkdir -p build/rootfs_mayn64/src/mcc
	@mkdir -p build/rootfs_mayn64/src/maynix/user
	@mkdir -p build/rootfs_mayn64/usr/include
	@mkdir -p build/rootfs_mayn64/usr/lib
	for part in $(SH_LIB_PARTS); do cp $(OBJ)/libc/$$part.64.sh.mo build/rootfs_mayn64/usr/lib/$$part.mo; done
	rm -f build/rootfs_mayn64/usr/lib/syscalls.mo
	@mkdir -p build/rootfs_mayn64/usr/man
	cp -r apps/* build/rootfs_mayn64/src/maynix/apps/
	cp -r boot/* build/rootfs_mayn64/src/maynix/boot/
	cp -r drivers/* build/rootfs_mayn64/src/maynix/drivers/
	cp -r kernel/* build/rootfs_mayn64/src/maynix/kernel/
	cp -r libc/* build/rootfs_mayn64/src/maynix/libc/
	cp -r sh/* build/rootfs_mayn64/src/maynix/sh/
	cp -r toolchain/* build/rootfs_mayn64/src/maynix/toolchain/
	for f in mcc/*.c mcc/*.h; do \
		if [ -f "$$f" ]; then cp "$$f" build/rootfs_mayn64/src/mcc/; fi; \
	done
	cp -r user/* build/rootfs_mayn64/src/maynix/user/
	cp -r include/* build/rootfs_mayn64/usr/include/
	rm -f build/rootfs_mayn64/usr/include/maynix/mexe_sys.h
	cp -r man/* build/rootfs_mayn64/usr/man/
	
	# Copy rootfs content
	cp -r rootfs/* build/rootfs_mayn64/
	: > build/rootfs_mayn64/.mfsmeta
	for f in $(SRC_FILES); do if [ -f "build/rootfs_mayn64/src/maynix/$$f" ]; then printf 'bytes /src/maynix/%s\n' "$$f" >> build/rootfs_mayn64/.mfsmeta; fi; done
	for f in $(MCC_SRC_FILES); do [ -f build/rootfs_mayn64/src/mcc/$${f##*/} ] && printf 'bytes /src/mcc/%s\n' "$${f##*/}" >> build/rootfs_mayn64/.mfsmeta; done
	find rootfs -type f \( -name '*.c' -o -name '*.h' -o -name '*.masm' -o -name '*.s' \) -print | while IFS= read -r f; do \
		rel="$${f#rootfs/}"; printf 'bytes /%s\n' "$$rel"; \
	done >> build/rootfs_mayn64/.mfsmeta
	rm -f build/rootfs_mayn64/bin/svcfixture
	touch $@

build/rootfs_mayn32: $(BUILD)/mkdisk $(GAMES32) $(BINS32) $(BUILD)/rootfs-built $(MAN_FILES)
	@mkdir -p build/rootfs_mayn32
	rm -f build/rootfs_mayn32/stage2_32.bin build/rootfs_mayn32/maynix32.bin
	# Copy binaries to rootfs directory structure
	@mkdir -p build/rootfs_mayn32/bin
	@mkdir -p build/rootfs_mayn32/sbin
	@mkdir -p build/rootfs_mayn32/src/maynix
	@mkdir -p build/rootfs_mayn32/etc
	@mkdir -p build/rootfs_mayn32/dev
	@mkdir -p build/rootfs_mayn32/tmp
	@mkdir -p build/rootfs_mayn32/usr
	
	# Copy system tools that should go in sbin (based on typical Unix conventions)
	cp $(BUILD)/bin_init32.mexe build/rootfs_mayn32/sbin/init
	cp $(BUILD)/bin_proccheck32.mexe build/rootfs_mayn32/sbin/proccheck
	cp $(BUILD)/bin_orphancheck32.mexe build/rootfs_mayn32/sbin/orphancheck

	# Copy all other binaries to bin directory with correct names (removing the "bin_" prefix)
	for f in $(BUILD)/bin_*32.mexe; do \
		if [ -f "$$f" ]; then \
			bin_name=$$(basename "$$f" | sed 's/^bin_//; s/32\.mexe$$//'); \
			if [ "$$bin_name" != "init" ] && [ "$$bin_name" != "proccheck" ] && [ "$$bin_name" != "orphancheck" ] && [ "$$bin_name" != "svcfixture" ]; then \
				cp "$$f" "build/rootfs_mayn32/bin/$$bin_name"; \
			fi; \
		fi; \
	done
	
	# Copy games to bin directory  
	rm -f build/rootfs_mayn32/bin/game_*32.mexe
	for f in $(BUILD)/game_*32.mexe; do \
		if [ -f "$$f" ]; then \
			bin_name=$$(basename "$$f" | sed 's/^game_//; s/32\.mexe$$//'); \
			cp "$$f" "build/rootfs_mayn32/bin/$$bin_name"; \
		fi; \
	done
	chmod 755 build/rootfs_mayn32/bin/* build/rootfs_mayn32/sbin/*
	
	# Copy source files to src/maynix preserving directory structure
	@mkdir -p build/rootfs_mayn32/src/maynix/apps
	@mkdir -p build/rootfs_mayn32/src/maynix/boot
	@mkdir -p build/rootfs_mayn32/src/maynix/drivers
	@mkdir -p build/rootfs_mayn32/src/maynix/kernel
	@mkdir -p build/rootfs_mayn32/src/maynix/libc
	@mkdir -p build/rootfs_mayn32/src/maynix/sh
	@mkdir -p build/rootfs_mayn32/src/maynix/toolchain
	@mkdir -p build/rootfs_mayn32/src/mcc
	@mkdir -p build/rootfs_mayn32/src/maynix/user
	@mkdir -p build/rootfs_mayn32/usr/include
	@mkdir -p build/rootfs_mayn32/usr/lib
	for part in $(SH_LIB_PARTS); do cp $(OBJ)/libc/$$part.32.sh.mo build/rootfs_mayn32/usr/lib/$$part.mo; done
	rm -f build/rootfs_mayn32/usr/lib/syscalls.mo
	@mkdir -p build/rootfs_mayn32/usr/man
	cp -r apps/* build/rootfs_mayn32/src/maynix/apps/
	cp -r boot/* build/rootfs_mayn32/src/maynix/boot/
	cp -r drivers/* build/rootfs_mayn32/src/maynix/drivers/
	cp -r kernel/* build/rootfs_mayn32/src/maynix/kernel/
	cp -r libc/* build/rootfs_mayn32/src/maynix/libc/
	cp -r sh/* build/rootfs_mayn32/src/maynix/sh/
	cp -r toolchain/* build/rootfs_mayn32/src/maynix/toolchain/
	for f in mcc/*.c mcc/*.h; do \
		if [ -f "$$f" ]; then cp "$$f" build/rootfs_mayn32/src/mcc/; fi; \
	done
	cp -r user/* build/rootfs_mayn32/src/maynix/user/
	cp -r include/* build/rootfs_mayn32/usr/include/
	rm -f build/rootfs_mayn32/usr/include/maynix/mexe_sys.h
	cp -r man/* build/rootfs_mayn32/usr/man/
	
	# Copy rootfs content
	cp -r rootfs/* build/rootfs_mayn32/
	: > build/rootfs_mayn32/.mfsmeta
	for f in $(SRC_FILES); do if [ -f "build/rootfs_mayn32/src/maynix/$$f" ]; then printf 'bytes /src/maynix/%s\n' "$$f" >> build/rootfs_mayn32/.mfsmeta; fi; done
	for f in $(MCC_SRC_FILES); do [ -f build/rootfs_mayn32/src/mcc/$${f##*/} ] && printf 'bytes /src/mcc/%s\n' "$${f##*/}" >> build/rootfs_mayn32/.mfsmeta; done
	find rootfs -type f \( -name '*.c' -o -name '*.h' -o -name '*.masm' -o -name '*.s' \) -print | while IFS= read -r f; do \
		rel="$${f#rootfs/}"; printf 'bytes /%s\n' "$$rel"; \
	done >> build/rootfs_mayn32/.mfsmeta
	rm -f build/rootfs_mayn32/bin/svcfixture
	touch $@

# Final disk image targets using the new rootfs structure
$(BUILD)/maynix64.img $(BUILD)/remote64.img: $(BUILD)/mkdisk $(BUILD)/stage2_64.bin $(BUILD)/maynix64.bin build/rootfs_mayn64
	$(BUILD)/mkdisk -64 -s2 $(BUILD)/stage2_64.bin -k $(BUILD)/maynix64.bin -rootfs build/rootfs_mayn64 -o $@

$(BUILD)/maynix32.img $(BUILD)/remote32.img: $(BUILD)/mkdisk $(BUILD)/stage2_32.bin $(BUILD)/maynix32.bin build/rootfs_mayn32
	$(BUILD)/mkdisk -32 -s2 $(BUILD)/stage2_32.bin -k $(BUILD)/maynix32.bin -rootfs build/rootfs_mayn32 -o $@

MKDISK_SRCS := $(foreach f,$(SRC_FILES),-f /src/$(f)=$(f)) $(foreach f,$(INC_FILES),-f /$(f)=$(f)) $(foreach f,$(MAN_FILES),-f /usr/$(f)=$(f))

$(BUILD)/game_cc64.mexe: $(CC_MAYN) $(LD_MAYN)
	$(MAKE) -C mcc selfhost
	cp mcc/build/mcc64.mexe $@

$(BUILD)/game_cc32.mexe: $(CC_MAYN) $(LD_MAYN)
	$(MAKE) -C mcc selfhost
	cp mcc/build/mcc32.mexe $@

$(BUILD)/game_as64.mexe: toolchain/maynix_as.c include/libc/selfhost.h $(CC_LEGACY) $(AS_MAYN) $(LD_MAYN) | $(OBJ)
	$(CC_LEGACY) --mexe -O2 -D__MAYN64__=1 -D__MAYN_MEX2__=1 --soc $(CURDIR)/include/maynix/soc.masm -o $(OBJ)/apps/as.64.masm $<
	$(AS_MAYN) --wide-relocs -c -O2 -o $(OBJ)/apps/as.64.mo $(OBJ)/apps/as.64.masm
	$(LD_MAYN) -64 -f mexe --org 0x6000000000000 --entry _mexe_entry -o $@ $(OBJ)/apps/as.64.mo

$(BUILD)/game_as32.mexe: toolchain/maynix_as.c include/libc/selfhost.h $(CC_LEGACY) $(AS_MAYN) $(LD_MAYN) | $(OBJ)
	$(CC_LEGACY) --mexe -O2 -D__MAYN32__=1 -D__MAYN_MEX2__=1 --soc $(CURDIR)/include/maynix/soc.masm -o $(OBJ)/apps/as.32.masm $<
	$(AS_MAYN) -32 -c -O2 -o $(OBJ)/apps/as.32.mo $(OBJ)/apps/as.32.masm
	$(LD_MAYN) -32 -f mexe --org 0x600000 --entry _mexe_entry -o $@ $(OBJ)/apps/as.32.mo

$(BUILD)/game_ld64.mexe: toolchain/maynix_ld.c include/libc/selfhost.h $(CC_LEGACY) $(AS_MAYN) $(LD_MAYN) | $(OBJ)
	$(CC_LEGACY) --mexe -O2 -D__MAYN64__=1 -D__MAYN_MEX2__=1 --soc $(CURDIR)/include/maynix/soc.masm -o $(OBJ)/apps/ld.64.masm $<
	$(AS_MAYN) --wide-relocs -c -O2 -o $(OBJ)/apps/ld.64.mo $(OBJ)/apps/ld.64.masm
	$(LD_MAYN) -64 -f mexe --org 0x6000000000000 --entry _mexe_entry -o $@ $(OBJ)/apps/ld.64.mo

$(BUILD)/game_ld32.mexe: toolchain/maynix_ld.c include/libc/selfhost.h $(CC_LEGACY) $(AS_MAYN) $(LD_MAYN) | $(OBJ)
	$(CC_LEGACY) --mexe -O2 -D__MAYN32__=1 -D__MAYN_MEX2__=1 --soc $(CURDIR)/include/maynix/soc.masm -o $(OBJ)/apps/ld.32.masm $<
	$(AS_MAYN) -32 -c -O2 -o $(OBJ)/apps/ld.32.mo $(OBJ)/apps/ld.32.masm
	$(LD_MAYN) -32 -f mexe --org 0x600000 --entry _mexe_entry -o $@ $(OBJ)/apps/ld.32.mo

$(BUILD)/game_%64.mexe: apps/%.c $(HDRS) $(SH_LIB_OBJS64) $(CC_MAYN) $(LD_MAYN) | $(OBJ)
	$(CC_MAYN) -m64 -O2 -c --mexe -Iinclude/libc -Iinclude/maynix -o $(OBJ)/apps/$*.64.mo $<
	$(LD_MAYN) -64 -f mexe --org 0x6000000000000 --entry _mexe_entry -o $@ $(OBJ)/apps/$*.64.mo $(SH_LIB_ARGS64)

$(BUILD)/game_%32.mexe: apps/%.c $(HDRS) $(SH_LIB_OBJS32) $(CC_MAYN) $(LD_MAYN) | $(OBJ)
	$(CC_MAYN) -m32 -O2 -c --mexe -Iinclude/libc -Iinclude/maynix -o $(OBJ)/apps/$*.32.mo $<
	$(LD_MAYN) -32 -f mexe --org 0x600000 --entry _mexe_entry -o $@ $(OBJ)/apps/$*.32.mo $(SH_LIB_ARGS32)

SMALLWEB_HDRS := apps/smallweb_core.h apps/sw_proto.h apps/smallweb_page.h include/libc/crypto.h libc/crypto.c libc/crypto_x25519.h include/libc/tls.h libc/tls.c
$(BUILD)/game_smallweb64.mexe $(BUILD)/game_smallweb32.mexe $(BUILD)/game_smallweb-tui64.mexe $(BUILD)/game_smallweb-tui32.mexe: $(SMALLWEB_HDRS)

$(BUILD)/game_smallweb64.mexe $(BUILD)/game_smallweb-tui64.mexe: $(BUILD)/game_%64.mexe: apps/%.c $(HDRS) $(SH_LIB_OBJS64) $(CC_MAYN) $(LD_MAYN) | $(OBJ)
	$(CC_MAYN) -m64 -O2 -c --mexe -Iinclude/libc -Iinclude/maynix -o $(OBJ)/apps/$*.64.mo $<
	$(LD_MAYN) -64 -f mexe --org 0x6000000000000 --entry _mexe_entry -o $@ $(OBJ)/apps/$*.64.mo $(SH_LIB_ARGS64)

$(BUILD)/game_smallweb32.mexe $(BUILD)/game_smallweb-tui32.mexe: $(BUILD)/game_%32.mexe: apps/%.c $(HDRS) $(SH_LIB_OBJS32) $(CC_MAYN) $(LD_MAYN) | $(OBJ)
	$(CC_MAYN) -m32 -O2 -c --mexe -Iinclude/libc -Iinclude/maynix -o $(OBJ)/apps/$*.32.mo $<
	$(LD_MAYN) -32 -f mexe --org 0x600000 --entry _mexe_entry -o $@ $(OBJ)/apps/$*.32.mo $(SH_LIB_ARGS32)

$(BUILD)/game_browser64.mexe $(BUILD)/game_browser32.mexe: apps/browser_page.h include/libc/crypto.h libc/crypto.c libc/crypto_x25519.h include/libc/tls.h libc/tls.c
$(BUILD)/bin_curl64.mexe $(BUILD)/bin_curl32.mexe: user/curl_http.h include/libc/crypto.h libc/crypto.c libc/crypto_x25519.h include/libc/tls.h libc/tls.c

# Bootable 2-Stage Disk Images (Stage-2 + Pure SMP Kernel + MFS3 + /bin Tools/Apps + All Sources/Headers)
$(BUILD)/remote64.img: $(BUILD)/bin_remotecheck64.mexe
$(BUILD)/remote32.img: $(BUILD)/bin_remotecheck32.mexe

# $(BUILD)/maynix64.img $(BUILD)/remote64.img: $(BUILD)/mkdisk $(BUILD)/stage2_64.bin $(BUILD)/maynix64.bin $(GAMES64) $(BINS64) $(SRC_FILES) $(INC_FILES) $(MAN_FILES) $(SSH_FILES) $(BUILD)/ssh-pack.cfg $(BUILD)/rootfs-built
# 	$(BUILD)/mkdisk -64 -s2 $(BUILD)/stage2_64.bin -k $(BUILD)/maynix64.bin \
# 		$(foreach g,$(GAMES),-b $(g)=$(BUILD)/game_$(g)64.mexe) \
# 		-b gui=$(BUILD)/game_wm64.mexe \
# 		$(foreach b,$(ALL_USER_BINS),-b $(b)=$(BUILD)/bin_$(b)64.mexe) \
# 		$(MKDISK_SRCS) $(SSH_PACK) $(if $(filter $(BUILD)/remote64.img,$@),-b remotecheck=$(BUILD)/bin_remotecheck64.mexe) -rootfs $(BUILD)/rootfs -o $@

# $(BUILD)/maynix32.img $(BUILD)/remote32.img: $(BUILD)/mkdisk $(BUILD)/stage2_32.bin $(BUILD)/maynix32.bin $(GAMES32) $(BINS32) $(SRC_FILES) $(INC_FILES) $(MAN_FILES) $(SSH_FILES) $(BUILD)/ssh-pack.cfg $(BUILD)/rootfs-built
# 	$(BUILD)/mkdisk -32 -s2 $(BUILD)/stage2_32.bin -k $(BUILD)/maynix32.bin \
# 		$(foreach g,$(GAMES),-b $(g)=$(BUILD)/game_$(g)32.mexe) \
# 		-b gui=$(BUILD)/game_wm32.mexe \
# 		$(foreach b,$(ALL_USER_BINS),-b $(b)=$(BUILD)/bin_$(b)32.mexe) \
# 		$(MKDISK_SRCS) $(SSH_PACK) $(if $(filter $(BUILD)/remote32.img,$@),-b remotecheck=$(BUILD)/bin_remotecheck32.mexe) -rootfs $(BUILD)/rootfs -o $@

run: all
	$(EMU64) --cfg $(EMU64_CFG) -B $(BUILD)/maynix64.img -c 0:$(BUILD)/stage1_64.bin

run32: all
	$(EMU32) --cfg $(EMU32_CFG) -B $(BUILD)/maynix32.img -c 0:$(BUILD)/stage1_32.bin

run-gui: all
	$(EMU64) --cfg $(EMU64_CFG) -G -B $(BUILD)/maynix64.img -c 0:$(BUILD)/stage1_64.bin

run-gui32: all
	$(EMU32) --cfg $(EMU32_CFG) -G -B $(BUILD)/maynix32.img -c 0:$(BUILD)/stage1_32.bin

run-wm: run-gui

test-apps: $(CC_MAYN) $(LD_MAYN) $(SH_LIB_OBJS64) $(SH_LIB_OBJS32) | $(OBJ)
	@echo "=== Host Cross-Compilation of Userspace MEXE Apps (mcc --mexe -> maynix_ld -f mexe) ==="
	@for app in hello fib opt bank; do \
		$(CC_MAYN) -m64 -O2 -c --mexe -Iinclude/libc -Iinclude/maynix -o $(OBJ)/apps/$$app.64.mo apps/$$app.c; \
		$(LD_MAYN) -64 -f mexe --org 0x6000000000000 --entry _mexe_entry -o $(BUILD)/app_$${app}64.mexe $(OBJ)/apps/$$app.64.mo $(SH_LIB_ARGS64); \
		$(CC_MAYN) -m32 -O2 -c --mexe -Iinclude/libc -Iinclude/maynix -o $(OBJ)/apps/$$app.32.mo apps/$$app.c; \
		$(LD_MAYN) -32 -f mexe --org 0x600000 --entry _mexe_entry -o $(BUILD)/app_$${app}32.mexe $(OBJ)/apps/$$app.32.mo $(SH_LIB_ARGS32); \
	done

$(BUILD)/test_mfs64.mexe: $(OBJ)/tests/mfs_cache.64.sh.mo $(SH_LIB_OBJS64) $(LD_MAYN)
	$(LD_MAYN) -64 -f mexe --org 0x6000000000000 --entry _mexe_entry -o $@ $(firstword $^) $(SH_LIB_ARGS64)

$(BUILD)/test_mfs32.mexe: $(OBJ)/tests/mfs_cache.32.sh.mo $(SH_LIB_OBJS32) $(LD_MAYN)
	$(LD_MAYN) -32 -f mexe --org 0x600000 --entry _mexe_entry -o $@ $(firstword $^) $(SH_LIB_ARGS32)

.PHONY: test-mfs test-dma
test-mfs test-dma: all $(BUILD)/test_mfs64.mexe $(BUILD)/test_mfs32.mexe
	bash tools/test_mfs.sh "$@" "$(EMU64)" "$(EMU64_CFG)" "$(EMU32)" "$(EMU32_CFG)"

test-emu: all
	@cp $(BUILD)/maynix64.img $(BUILD)/test64.img
	@cp $(BUILD)/maynix32.img $(BUILD)/test32.img
	@echo "=== MAYNIX 1.0 (64b, 22 linked .mo + Self-Hosted CC/AS/LD + /bin Tools + vi + 640x480 WM) ==="
	@printf 'uname\ndmesg\ndf\nfsck\nkfstest\ncores\nls /bin\nstat /etc/wm.conf\ntouch /tmp/pfile\nchmod 0751 /tmp/pfile\nln -s /tmp/pfile /tmp/plink\nls -l /tmp\nstat /tmp/plink\nhexdump /etc/hostname\nvi /tmp/note.txt\niMAYNIX vi works!\033:wq\ncat /tmp/note.txt\ncd /src\ncc hello.c -o /bin/hello\ncc fib.c -o /bin/fib\ncc -O0 opt.c -o /bin/opt0\ncc -O2 opt.c -o /bin/opt2\ncc bank.c -o /bin/bank\ncc full_c.c -o /bin/full_c\ncc bigfs.c -o /bin/bigfs\ncc -c hello.c -o /tmp/h.mo\nld /tmp/h.mo --library /usr/lib/stdio.mo -o /bin/hld\nas add.s -o /bin/add\ndis /bin/add\nhello | wc\nfib &\nopt2 &\nwait\nopt0\nbank\nfull_c\nbigfs\nstat /tmp/big.dat\nhld\nadd\necho $$?\nsmpbench\ncores\nhwbench\nwm\npreempt\nps\ndf\nfsck\nsync\nhalt\n' | $(EMU64) --cfg $(EMU64_CFG) --max-cycles 10000000000 -B $(BUILD)/test64.img --fb-out $(BUILD)/maynix_wm64.ppm -c 0:$(BUILD)/stage1_64.bin | tee $(BUILD)/emu64-test.log
	@grep -q 'kfstest: ALL PASS' $(BUILD)/emu64-test.log
	@grep -q 'fsck: clean' $(BUILD)/emu64-test.log
	@grep -q 'MAYNIX halted' $(BUILD)/emu64-test.log
	@! grep -E 'exec:|command not found|\[fault\]|FAIL' $(BUILD)/emu64-test.log
	@echo "=== MAYNIX 1.0 (64b) 2-Stage Reboot Persistence (Auto-Mounted MFS3!) ==="
	@printf 'lshw\nfsck\nstat /tmp/pfile\nstat /tmp/plink\nschedtest\nenv\necho $$PATH\necho $$INCLUDE_DIRS\nexport FOO=maynix_env\necho $$FOO\nunset FOO\nexport PATH=/bin:/tmp\nwm &\nwait\nps\ndf\nman -l\nman ls | cat\nman mde | cat\nman 5 mde.conf | cat\nman 3 stdlib | cat\nman 3 wm | cat\nman -k undo\nls /include/libc\nls /src/kernel\nstat /src/toolchain/maynix_cc.c\nhead /src/apps/spider.c\ncat /tmp/note.txt\nstat /tmp/big.dat\nhello\nfib\nopt2\nbank\nfull_c\nbigfs\nflappy -d\nsnake -d\nmines -d\nsolitaire -d\nspider -d\nterm -d\ncalc -d\nedit -d\nfiles -d\nsysmon -d\nmde -d\nhalt\n' | $(EMU64) --cfg $(EMU64_CFG) --max-cycles 10000000000 -B $(BUILD)/test64.img --fb-out $(BUILD)/maynix_mde64.ppm -c 0:$(BUILD)/stage1_64.bin | tee $(BUILD)/emu64-test.log
	@grep -q 'fsck: clean' $(BUILD)/emu64-test.log
	@grep -q 'mode=0751' $(BUILD)/emu64-test.log
	@grep -q 'type=symlink' $(BUILD)/emu64-test.log
	@grep -q 'MAYNIX halted' $(BUILD)/emu64-test.log
	@! grep -E 'exec:|command not found|\[fault\]|FAIL' $(BUILD)/emu64-test.log
	@echo "=== MAYNIX 1.0 (32b, pure kernel + standalone /bin/* + WM) 2-Stage Boot ==="
	@printf 'uname\ndmesg\nfsck\nkfstest\ncc /src/fib.c -o /bin/fib\ncc -O0 /src/opt.c -o /bin/opt0\ncc -O2 /src/opt.c -o /bin/opt2\ncc /src/bank.c -o /bin/bank\ncc /src/full_c.c -o /bin/full_c\nas /src/add.s -o /bin/add\nfib\nopt2\nbank\nfull_c\nadd\necho $$?\nsmpbench\nhwbench\npreempt\nwm\nterm -d\ncalc -d\nedit -d\nfiles -d\nsysmon -d\nmde -d\nhalt\n' | $(EMU32) --cfg $(EMU32_CFG) --max-cycles 10000000000 -B $(BUILD)/test32.img -c 0:$(BUILD)/stage1_32.bin | tee $(BUILD)/emu32-test.log
	@grep -q 'kfstest: ALL PASS' $(BUILD)/emu32-test.log
	@grep -q 'fsck: clean' $(BUILD)/emu32-test.log

	@grep -q 'wm: 640x480' $(BUILD)/emu32-test.log
	@grep -q 'term: windowed <libc/wm.h> demo frame OK' $(BUILD)/emu32-test.log
	@grep -q 'sysmon: windowed <libc/wm.h> demo frame OK' $(BUILD)/emu32-test.log
	@grep -q 'mde: 640x480' $(BUILD)/emu32-test.log
	@grep -q 'MAYNIX halted' $(BUILD)/emu32-test.log
	@! grep -E 'exec:|command not found|\[fault\]|FAIL' $(BUILD)/emu32-test.log

test-sh: all
	@cp $(BUILD)/maynix64.img $(BUILD)/test_sh64.img
	@cp $(BUILD)/maynix32.img $(BUILD)/test_sh32.img
	@echo "=== MAYNIX /bin/sh POSIX Shell Suite (64b) ==="
	@printf '%s\n' \
		'echo "q1:'\''hi'\'' $$(( (3 + 4) * 6 - 10 / 2 ))"' \
		'x=10' \
		'echo "arith:$$((x += 5)):$$x"' \
		'echo "param:$${UNSET:-def}:$${SETME:=ok}:$${SETME:+yes}:$${#SETME}"' \
		'trim=foo/bar/baz.c' \
		'echo "trim:$${trim#*/}:$${trim##*/}:$${trim%/*}:$${trim%%/*}"' \
		'if [ -f /etc/hostname ] && [ 5 -gt 2 ]; then echo "if:ok"; else echo "if:bad"; fi' \
		'for i in a b c; do echo -n "$$i,"; done; echo ""' \
		'n=0; sum=0; while [ $$n -lt 4 ]; do n=$$((n+1)); sum=$$((sum+n)); done; echo "while:$$sum"' \
		'add() { local s=$$(( $$1 + $$2 )); echo $$s; return 7; }; r=$$(add 19 23); rc=$$?; echo "func:$$r:$$rc"' \
		'( x=99; exit 3 ); echo "sub:$$?:$$x"' \
		'case /src/hello.c in *.h) echo "case:h";; *.c) echo "case:c";; esac' \
		'echo "herestr:" $$(cat <<< "hello-herestr")' \
		'cat <<HDEND > /tmp/hd.txt' \
		'line1' \
		'line2' \
		'HDEND' \
		'wc /tmp/hd.txt' \
		'printf "%s\n" "#!/bin/sh" '\''echo script:$$#:$$1:$$2'\'' > /tmp/t.sh' \
		'sh /tmp/t.sh alpha beta' \
		'/tmp/t.sh gamma delta' \
		'alias greet="echo aliased"' \
		'greet world' \
		'unalias greet' \
		'for f in /etc/*.conf; do echo "glob:$$f"; done' \
		'echo "cmdsub:$$(echo hi | wc)"' \
		'ls /no_such_dir 2> /tmp/err.txt || true; echo "e2:" $$(cat /tmp/err.txt | wc)' \
		'echo "inc_ok=77" > /tmp/inc.sh; source /tmp/inc.sh; echo "src:$$inc_ok"' \
		'u=0; until [ $$u -ge 5 ]; do u=$$((u+1)); if [ $$u -eq 2 ]; then continue; fi; if [ $$u -eq 4 ]; then break; fi; echo "u:$$u"; done' \
		'set -- one two three; shift; echo "shf:$$#:$$1:$$2"' \
		'sh -c '\''echo shc:$$((8*9)):$$1'\'' _ argx' \
		'false || echo "or:ok"' \
		'true && echo "and:ok"' \
		'! false && echo "not:ok"' \
		'halt' \
		| $(EMU64) --cfg $(EMU64_CFG) --max-cycles 500000000 -B $(BUILD)/test_sh64.img -c 0:$(BUILD)/stage1_64.bin | tee $(BUILD)/sh64-test.log
	@grep -q "q1:'hi' 37" $(BUILD)/sh64-test.log
	@grep -q "arith:15:15" $(BUILD)/sh64-test.log
	@grep -q "param:def:ok:yes:2" $(BUILD)/sh64-test.log
	@grep -q "trim:bar/baz.c:baz.c:foo/bar:foo" $(BUILD)/sh64-test.log
	@grep -q "if:ok" $(BUILD)/sh64-test.log
	@grep -q "a,b,c," $(BUILD)/sh64-test.log
	@grep -q "while:10" $(BUILD)/sh64-test.log
	@grep -q "func:42:7" $(BUILD)/sh64-test.log
	@grep -q "sub:3:15" $(BUILD)/sh64-test.log
	@grep -q "case:c" $(BUILD)/sh64-test.log
	@grep -q "herestr: hello-herestr" $(BUILD)/sh64-test.log
	@grep -q "2 2 12" $(BUILD)/sh64-test.log
	@grep -q "script:2:alpha:beta" $(BUILD)/sh64-test.log
	@grep -q "script:2:gamma:delta" $(BUILD)/sh64-test.log
	@grep -q "aliased world" $(BUILD)/sh64-test.log
	@grep -q "glob:/etc/mde.conf" $(BUILD)/sh64-test.log
	@grep -q "src:77" $(BUILD)/sh64-test.log
	@grep -q "u:1" $(BUILD)/sh64-test.log
	@grep -q "u:3" $(BUILD)/sh64-test.log
	@! grep -q "u:2" $(BUILD)/sh64-test.log
	@! grep -q "u:4" $(BUILD)/sh64-test.log
	@grep -q "shf:2:two:three" $(BUILD)/sh64-test.log
	@grep -q "shc:72:argx" $(BUILD)/sh64-test.log
	@grep -q "or:ok" $(BUILD)/sh64-test.log
	@grep -q "and:ok" $(BUILD)/sh64-test.log
	@grep -q "not:ok" $(BUILD)/sh64-test.log
	@grep -q "MAYNIX halted" $(BUILD)/sh64-test.log
	@echo "=== MAYNIX /bin/sh POSIX Shell Suite (32b) ==="
	@printf '%s\n' \
		'echo "arith32:$$(( (3 + 4) * 6 - 10 / 2 ))"' \
		'for i in x y; do echo "for32:$$i"; done' \
		'add() { local s=$$(( $$1 + $$2 )); echo $$s; return 5; }; r=$$(add 20 22); echo "func32:$$r:$$?"' \
		'( z=9; exit 4 ); echo "sub32:$$?"' \
		'halt' \
		| $(EMU32) --cfg $(EMU32_CFG) --max-cycles 500000000 -B $(BUILD)/test_sh32.img -c 0:$(BUILD)/stage1_32.bin | tee $(BUILD)/sh32-test.log
	@grep -q "arith32:37" $(BUILD)/sh32-test.log
	@grep -q "for32:x" $(BUILD)/sh32-test.log
	@grep -q "func32:42:5" $(BUILD)/sh32-test.log
	@grep -q "sub32:4" $(BUILD)/sh32-test.log
	@grep -q "MAYNIX halted" $(BUILD)/sh32-test.log

.PHONY: bench-crypto
bench-crypto: | $(BUILD)
	$(HOST_CC) -o $(BUILD)/bench_crypto tests/bench_crypto.c libc/crypto.c
	$(BUILD)/bench_crypto

test-tls: | $(BUILD)
	$(HOST_CC) -o $(BUILD)/test_tls tests/test_tls.c libc/tls.c
	$(BUILD)/test_tls
	$(HOST_CC) -DCRYPTO_X25519_SMALL_WORDS -o $(BUILD)/test_tls_small tests/test_tls.c libc/tls.c
	$(BUILD)/test_tls_small

test-net: all test-tls
	$(HOST_CC) -o $(BUILD)/test_curl tests/test_curl.c
	$(BUILD)/test_curl
	@cp $(BUILD)/maynix64.img $(BUILD)/test_net64.img
	@cp $(BUILD)/maynix32.img $(BUILD)/test_net32.img
	@echo "=== MAYNIX Ethernet + IPv4/ARP/ICMP/UDP/TCP Suite (64b) ==="
	@printf 'ifconfig\nnettest\narp\nping -c 2 10.0.2.2\nhttpget 10.0.2.3 80 /\ncurl --version\ncurl -s http://10.0.2.3/\ncurl -i -s http://10.0.2.3/\ncurl -s -o /tmp/curl_out.txt -w "code=%%{http_code} bytes=%%{size_download}\\n" http://10.0.2.3/\ncat /tmp/curl_out.txt\necho "file=$$(curl -s file:///etc/hostname)"\ncurl -v -I http://10.0.2.3/\nman curl | head -n 4\nhalt\n' | $(EMU64) --cfg $(EMU64_CFG) --max-cycles 500000000 -B $(BUILD)/test_net64.img -c 0:$(BUILD)/stage1_64.bin | tee $(BUILD)/net64-test.log
	@grep -q 'nettest: ALL PASS' $(BUILD)/net64-test.log
	@grep -q 'Hello from MAYN Virtual Network!' $(BUILD)/net64-test.log
	@grep -q 'curl 1.0 (MAYNIX' $(BUILD)/net64-test.log
	@grep -q 'HTTP/1.0 200 OK' $(BUILD)/net64-test.log
	@grep -q 'code=200 bytes=33' $(BUILD)/net64-test.log
	@grep -q 'file=maynix' $(BUILD)/net64-test.log
	@grep -q '> HEAD / HTTP/1.1' $(BUILD)/net64-test.log
	@grep -q 'MAYNIX halted' $(BUILD)/net64-test.log
	@echo "=== MAYNIX Ethernet + IPv4/ARP/ICMP/UDP/TCP Suite (32b) ==="
	@printf 'ifconfig\nnettest\narp\nping -c 2 10.0.2.2\nhttpget 10.0.2.3 80 /\ncurl --version\ncurl -s http://10.0.2.3/\ncurl -i -s http://10.0.2.3/\ncurl -s -o /tmp/curl_out.txt -w "code=%%{http_code} bytes=%%{size_download}\\n" http://10.0.2.3/\ncat /tmp/curl_out.txt\necho "file=$$(curl -s file:///etc/hostname)"\ncurl -v -I http://10.0.2.3/\nhalt\n' | $(EMU32) --cfg $(EMU32_CFG) --max-cycles 500000000 -B $(BUILD)/test_net32.img -c 0:$(BUILD)/stage1_32.bin | tee $(BUILD)/net32-test.log
	@grep -q 'nettest: ALL PASS' $(BUILD)/net32-test.log
	@grep -q 'Hello from MAYN Virtual Network!' $(BUILD)/net32-test.log
	@grep -q 'curl 1.0 (MAYNIX' $(BUILD)/net32-test.log
	@grep -q 'HTTP/1.0 200 OK' $(BUILD)/net32-test.log
	@grep -q 'code=200 bytes=33' $(BUILD)/net32-test.log
	@grep -q 'file=maynix' $(BUILD)/net32-test.log
	@grep -q '> HEAD / HTTP/1.1' $(BUILD)/net32-test.log
	@grep -q 'MAYNIX halted' $(BUILD)/net32-test.log

test-rtl: all
	@if [ ! -x "$(RTL32)" ] || [ ! -x "$(RTL64)" ]; then $(MAKE) -C $(MAYN_ROOT) rtl-mp; fi
	@cp $(BUILD)/maynix32.img $(BUILD)/test_rtl32.img
	@cp $(BUILD)/maynix64.img $(BUILD)/test_rtl64.img
	@echo "=== MAYNIX 1.0 (32b, 2-Stage Disk Boot + /bin/sh + SMP) on 4-Core Verilator RTL ==="
	@cd $(MAYN_ROOT) && printf 'uname\nfsck\necho "rtl32:$$((6*7))"\nsmpbench\ncores\nhwbench\nifconfig\nnettest --loopback\nhalt\n' | build/mayn32_mp_rtl -v -B maynix/build/test_rtl32.img -c 0:maynix/build/stage1_32.bin | tee maynix/build/rtl32-test.log
	@grep -q 'fsck: clean' $(BUILD)/rtl32-test.log
	@grep -q 'rtl32:42' $(BUILD)/rtl32-test.log
	@grep -q 'SMP parallel tasks (6 C jobs): sum=91 core_mask=14' $(BUILD)/rtl32-test.log
	@grep -q 'DMA bank-copy (64w): OK' $(BUILD)/rtl32-test.log
	@grep -q 'nettest: ALL PASS' $(BUILD)/rtl32-test.log
	@grep -q 'MAYNIX halted' $(BUILD)/rtl32-test.log
	@! grep -E 'OFFLINE|FAIL|command not found' $(BUILD)/rtl32-test.log
	@echo "=== MAYNIX 1.0 (64b, 2-Stage Disk Boot + /bin/sh + SMP) on 4-Core Verilator RTL ==="
	@cd $(MAYN_ROOT) && printf 'uname\nfsck\necho "rtl64:$$((6*7))"\nsmpbench\ncores\nhwbench\nifconfig\nnettest --loopback\nhalt\n' | build/mayn64_mp_rtl -v -B maynix/build/test_rtl64.img -c 0:maynix/build/stage1_64.bin | tee maynix/build/rtl64-test.log
	@grep -q 'fsck: clean' $(BUILD)/rtl64-test.log
	@grep -q 'rtl64:42' $(BUILD)/rtl64-test.log
	@grep -q 'SMP parallel tasks (6 C jobs): sum=91 core_mask=14' $(BUILD)/rtl64-test.log
	@grep -q 'DMA bank-copy (64w): OK' $(BUILD)/rtl64-test.log
	@grep -q 'nettest: ALL PASS' $(BUILD)/rtl64-test.log
	@grep -q 'MAYNIX halted' $(BUILD)/rtl64-test.log
	@! grep -E 'OFFLINE|FAIL|command not found' $(BUILD)/rtl64-test.log

test-mdb: all
	bash tools/test_mdb.sh

test-browser: all
	$(HOST_CC) -o $(BUILD)/test_browser_page tests/browser_page.c
	$(BUILD)/test_browser_page
	bash tools/test_browser.sh

test-smallweb: all
	$(HOST_CC) -Wno-unused-function -o $(BUILD)/test_smallweb tests/smallweb.c
	$(BUILD)/test_smallweb
	bash tools/test_smallweb.sh

test: test-apps test-mfs test-dma test-emu test-sh test-net test-rtl test-mdb test-browser test-smallweb test-remote-proto

clean:
	rm -rf $(BUILD)

.PHONY: test-init test-supervisor
test-init: all
	sh tools/test_init.sh

test-supervisor: all $(BUILD)/bin_svcfixture64.mexe $(BUILD)/bin_svcfixture32.mexe
	sh tools/test_supervisor.sh
	sh tools/test_service_smp.sh

.PHONY: test-service-smp
test-service-smp: all $(BUILD)/bin_svcfixture64.mexe $(BUILD)/bin_svcfixture32.mexe
	sh tools/test_service_smp.sh
