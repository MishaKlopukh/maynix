# MAYNIX 1.0

**MAYNIX** is a Unix-like multiprocessor operating system built from **22 separately compiled `.c`/`.masm` translation units** (`maynix_cc -c` → `maynix_as -c` → MOBJ v2 `.mo` objects → linked by `maynix_ld`), featuring a **2-stage disk bootloader**, **banked memory VMM**, **full self-hosting native toolchain (`cc`, `as`, `ld`)**, **pure userspace `libc` + POSIX-like syscall ABI**, **35 real `/bin/*` executables** (including a **CLI `vi` editor**), and a **configurable high-resolution (`640×480` default, up to `1280×720`) multi-instance graphical Window Manager with a Graphical Text Editor**.

It runs identically on **MAYN64** and **MAYN32** C emulators, **4-core Verilator RTL**, and FPGA targets.

## Key Features
- **True Self-Hosting Optimizing Toolchain (`toolchain/maynix_cc.c`, `toolchain/maynix_as.c`, `tools/maynix_ld.c`)**:
  - The **exact same** optimizing C compiler (`-O0`/`-O1`/`-O2`, `-c`, `--mexe`, structs, pointers, `sizeof`, variadics, `static`/`extern`), 2-pass optimizing macro assembler (`-O`, `-c` MOBJ v2, relaxation, peephole, IP-rel SWI), and multi-object linker (`maynix_ld`) run **both on host AND natively on MAYN64 / MAYN32** (`cc_native`, `as_native`, `ld_native` packed on disk and dispatched on-chip via `/bin/cc`, `/bin/as`, `/bin/ld`).
  - Supports full separate compilation & linking on-chip (`cc -c a.c -o a.mo` → `ld a.mo -o prog`).
- **MFS3 Block-Allocated Disk Filesystem & SHRAM LRU Cache (`kernel/fs.h`, `kernel/fs.c`)**:
  - Real block-allocated on-disk filesystem on Block Disk (`Tile 0x400`, 1,280 blocks = 320 Kw): Superblock (`MFS3`), allocation bitmap, 96-inode table (6 direct + 1 indirect block pointer → up to **67,072 words/file**), and 256-word data blocks.
  - Backed by a **223-block (57,088-word) write-back LRU block cache** in SHRAM (`MFS_WIN_BASE`: `0x5000000000000` on MAYN64, `0x500000` on MAYN32), with automatic cold-boot auto-mount and transparent RAM-disk fallback on diskless Verilator RTL.
- **True Single-Image SMP (`drivers/smp.c`, `kernel/proc.c`)**:
  - Core 0 (BSP) copies its live kernel into Cores `1..N-1` through the per-core blocks of shared System Control Tile `0x380` (`smp_boot_aps`); AP cores run `smp_ap_main()` pulling `READY` tasks and standalone MEXE binaries from a spinlock-protected SHRAM run queue (`&` / `wait` in `sh`, live multi-core `ps` and `cores`).
  - The kernel enumerates extensible 16-bit hardware class descriptors and atomically provisions manifest-declared resources. `MXR2` executables request class, capabilities, min/preferred/max instances, and fixed or automatic user windows; old MEXE/MEX2 files remain compatible.
- **2-Stage Disk Bootloader (`boot/stage1.masm`, `boot/stage2.c`, `tools/mkdisk.c`)**:
  - Stage-1 ROM reads `MXBT` Sector 0 and loads Stage-2 at `0xF800`; Stage-2 probes arch/SMP/tiles, populates `MXBI` in `SHRAM[0..13]` (including disk LBAs for `cc_native`, `as_native`, `ld_native`), loads the linked kernel into `0x0040..`, and boots it.
- **Userspace `libc`, POSIX-like Syscall ABI & Real `/bin/*` Executables (`include/libc/`, `libc/syscalls.c`, `user/bins.c`, `user/vi.c`, `user/sh.c`)**:
  - Modular userspace headers (`stdio.h`, `unistd.h`, `stdlib.h`, `string.h`, `ctype.h`) invoke the kernel syscall vector (`SHRAM_BASE + 0x11`: `0x1000000000011` on MAYN64, `0x100011` on MAYN32) for `open`/`close`/`read`/`write`/`stat`/`readdir`/`unlink`/`mkdir`/`chdir`/`rename`/`getcwd`/`argc`/`argv`/`bank_*`/`cc`/`as`/`ld`.
  - `sh` is a real Unix shell (only true builtins: `cd`, `pwd`, `sync`, `mount`, `uptime`, `help`, `exit`/`halt`); all other commands resolve on `/bin/` and `exec` with `argc`/`argv`, pipelines (`|`), redirection (`>`, `>>`, `<`), and `$?`.
  - 35 `/bin/*` executables including `ls`, `cat`, `wc`, `grep`, `head`, `tail`, `cp`, `mv`, `rm`, `mkdir`, `touch`, `stat`, `hexdump`, `diff`, `sort`, `uniq`, `echo`, **`vi`** (modal Normal/Insert/Command editor), **`cc`**, **`as`**, **`ld`**, `dis`, `wm`, and system tools.
- **Configurable High-Res Display (`Tile 0x800`) & Multi-Instance Window Manager (`user/wm.c`)**:
  - Display tile supports dynamic resolution switching (`FB_CTRL = 5 SET_MODE`, default `640×480`, up to `1280×720`) with 12-bit mouse coordinates and full shifted text input.
  - Configurable via `/etc/wm.conf` (`width`, `height`, `taskbar`, `bg`, `bar`, `accent`).
  - Dynamic multi-instance window pool (up to 12 concurrent windows: multiple Terminals `+TRM`, multiple Graphical Text Editors `+EDT` with Save/Ctrl+S, File Browsers `+FLS` that open files in Editor, HW-Divider Calculators `+CLC`, and live `SysMon`), Z-ordered dragging, `[X]` close, and taskbar window tabs.

## Quickstart
```sh
# Build host tools, self-hosted native cc/as/ld, 22-module linked kernel, and 64b/32b disk images
make

# Run full verification suite (host apps + 64b/32b 2-stage boot + reboot persistence + 32b/64b 4-core RTL)
make test

# Launch interactive 640x480 GUI desktop (SDL2)
make run-gui

# Cold-boot MAYNIX 1.0 interactively from disk image
make run      # 64-bit
make run32    # 32-bit
```

## Documentation
- [Native Telnet/SSH, credential provisioning, and the RNG tile](docs/REMOTE.md)
- Gopher and Gemini: `smallweb [URL]` opens the GUI; `smallweb-tui [URL]` opens the terminal browser. Both use the same protocol/navigation library and support `-d` for one-page smoke tests. See `man smallweb` for controls and TLS limitations. `make test-smallweb` runs parser and local protocol tests (host tests require OpenSSL, pkg-config, and localhost sockets).
- [Architecture, 2-Stage Boot & Banked VMM](docs/ARCHITECTURE.md)
- [Kernel Syscall ABI & MEXE Format](docs/SYSCALLS.md)
- [Optimizing Self-Hosting Toolchain (`cc`, `as`, `ld`, `dis`)](docs/TOOLCHAIN.md)
- [Shell (`sh`), Coreutils, `vi`, & Multi-Instance WM](docs/USERLAND.md)
