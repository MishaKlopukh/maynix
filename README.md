# MAYNIX 1.0

**MAYNIX** is a Unix-like multiprocessor operating system with a **2-stage disk bootloader**, **banked memory & hardware resource provisioning** (designed for MAYN32's 64K-word per-core LRAM limit), **full SoC hardware drivers**, and an **optimizing self-hosting native toolchain** (`cc`, `as`, `dis`).

It runs identically on **MAYN64** and **MAYN32** C emulators, **4-core Verilator RTL**, and FPGA targets.

## Key Features
- **2-Stage Disk Bootloader (`boot/stage1.masm`, `boot/stage2.c`, `tools/mkdisk.c`)**:
  - **Stage-1 ROM** reads the `MXBT` boot superblock (Sector 0) from Block Disk (`Tile 0x400`) and loads Stage-2 into high LRAM (`0xC000`).
  - **Stage-2 Bootloader** probes architecture (64/32), SMP core count, and hardware tiles (`SHRAM`, `BLK`, `DMA`, `DIV`, `FPU`, `FB`, `PS2`, `CoreCtrl`), writes `boot_info_t` (`MXBI`) into `SHRAM[0x0000..0x0007]`, loads the kernel into low LRAM (`0x0040..`), and boots it.
- **Banked Memory VMM & Resource Provisioning (`kernel/vmm.h`, `kernel/res.h`)**:
  - Manages all 8 Muxer Windows (`0..7`) and 16 × 4K-word hardware memory banks (`K`=kernel, `F`=MFS2, `.`=free user banks, `U`=allocated).
  - Moves the entire **MFS2** filesystem payload (`48 slots × 512 words = 24K words`) into SHRAM Banks 2..7 (**zero private LRAM consumed**).
  - Exposes `bank_alloc()`, `bank_map(slot, bank)`, and `bank_free(bank)` syscalls so MAYN32 user programs can dynamically map and use banked memory far beyond private LRAM.
  - Protects shared SoC tiles with the hardware SHRAM spinlock (`0x1FFFF`).
- **Optimizing Self-Hosting Toolchain (`toolchain/cc.h`, `as.h`, `dis.h`)**:
  - **`cc [-O0|-O2] <src.c> [-o <out>]`**: Multi-function C compiler with recursion, parameters, globals, 1D arrays, `#define`, `for`/`while`/`if`/`else`/`break`/`continue`, `+=`/`-=`/`++`/`--`, hardware `/` & `%`, string literals, kernel & bank syscalls, and an on-chip **`-O2` optimizer** (constant folding, algebraic identities, power-of-2 strength reduction, direct-immediate ALU operands).
  - **`as <src.s> [-o <out>]`**: 2-pass native MAYN assembler (`MOV`, `ADD`/`SUB`/`MUL`/`AND`/`OR`/`XOR`/`SHL`/`SHR`, `PUSH`/`POP`, `JMP`/`JZ`/`JNZ`/`CALL`/`RET`, `SYSCALL`, `.word`, labels).
  - **`dis <bin>`**: On-chip MEXE64 / MEXE32 disassembler.
- **Hardware Drivers & Multiprocessor SMP (`drivers/`)**:
  - Block Disk (`0x400`), DMA bank-to-bank engine (`0x500`), HW Divider (`0x600`), IEEE-754 FPU (`0x700`), 2D Blitter Framebuffer (`0x800`), PS/2 Input (`0x900`), and Dynamic Core Control / SMP parallel map (`0x380+k`, `0x200+k`).
- **Hardware-Timer Preemptive Multitasking & Unix Shell (`sh`)**:
  - Round-robin scheduler (`INT_PERIOD` + atomic `INT_RETI`), pipelines (`|`), redirection (`>`, `>>`, `<`), `$?`, `/bin` `PATH`, and 30+ coreutils/system tools (`lsmem`, `lstiles`, `dmesg`, `smpbench`, `hwbench`, `gui`, `preempt`, `ps`, `sync`, `mount`, `dis`, etc.).

## Quickstart
```sh
# Build Stage-1, Stage-2, Kernel, and bootable 64b/32b disk images
make

# Run full verification suite (64b & 32b 2-stage boot + reboot persistence + 32b & 64b 4-core RTL)
make test

# Cold-boot MAYNIX 1.0 interactively from disk image
make run      # 64-bit
make run32    # 32-bit
```

## Documentation
- [Architecture, 2-Stage Boot & Banked VMM](docs/ARCHITECTURE.md)
- [Kernel Syscall ABI & MEXE Format](docs/SYSCALLS.md)
- [Optimizing Self-Hosting Toolchain (`cc`, `as`, `dis`)](docs/TOOLCHAIN.md)
- [Shell (`sh`), Coreutils & System Tools](docs/USERLAND.md)
