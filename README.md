# MAYNIX

**MAYNIX** is a Unix-like operating system with a **self-hosting native toolchain** (`cc` and `as`) designed for the **MAYN64** and **MAYN32** multi-core processor architecture.

It runs identically on the 64-bit and 32-bit C emulators as well as 4-core Verilator RTL simulations and FPGA targets.

## Key Features
- **Hierarchical Unix Filesystem (`MFS`)**: Directories (`/`, `/bin`, `/etc`, `/src`, `/tmp`, `/dev`), relative/absolute path resolution (`.`, `..`), regular files, device nodes (`/dev/null`, `/dev/console`), native `MEXE` executables, and persistent Block Disk (`Tile 0x400`) `sync` / `mount`.
- **Self-Hosting On-Chip Toolchain**:
  - **`cc <src.c> -o <out>`** — Native C compiler running inside MAYNIX that emits `MEXE64` or `MEXE32` native binaries with embedded string pools and real kernel syscalls (`puts`, `putint`, `putc`, `getc`, `getpid`, `ticks`, `syscall`).
  - **`as <src.s> -o <out>`** — Native 2-pass MAYN assembler emitting `MEXE` binaries with label resolution and `SYSCALL` support.
- **Kernel Syscall ABI (`SHRAM[0x0010]`)**: Fixed ABI vector allowing compiled user binaries to invoke kernel services (`SYS_WRITE`, `SYS_READ`, `SYS_PUTS`, `SYS_PUTINT`, `SYS_GETPID`, `SYS_TICKS`, `SYS_SYNC`, etc.) through the unified FD/pipe layer.
- **Unix Shell (`sh`) & Coreutils**: Multi-stage pipelines (`cmd1 | cmd2`), I/O redirection (`>`, `>>`, `<`), `$?` exit status, `/bin` `PATH` lookup, plus `ls`, `cat`, `echo`, `pwd`, `cd`, `mkdir`, `rm`, `cp`, `touch`, `wc`, `grep`, `ps`, `free`, `df`, `uname`, `sync`, `mount`, `cores`, `preempt`.
- **Hardware-Timer Preemptive Multitasking**: Round-robin scheduler driven by `INT_PERIOD` (`0x3B`) with full 9-register context save/restore and atomic `RP`-preserving `INT_RETI` (`0x3E`).

## Quickstart
```sh
# Build MAYNIX (64-bit and 32-bit kernels)
make

# Run full verification suite (64b & 32b Emu + 32b & 64b 4-core Verilator RTL)
make test

# Boot MAYNIX interactively (64-bit, 4 cores, persistent disk)
make run
```

## Documentation
- [Architecture & Memory Map](docs/ARCHITECTURE.md)
- [Kernel Syscall ABI & MEXE Format](docs/SYSCALLS.md)
- [Self-Hosting Toolchain (`cc` & `as`)](docs/TOOLCHAIN.md)
- [Shell (`sh`) & Coreutils Reference](docs/USERLAND.md)
