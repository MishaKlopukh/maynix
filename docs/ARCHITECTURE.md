# MAYNIX 1.0 Architecture

## 2-Stage Cold Boot Flow
```
Block Disk (maynix64.img / maynix32.img)
  LBA 0        : MXBT Boot Superblock (stage2 LBA/size/entry, kernel LBA/size/entry, MFS LBA=256)
  LBA 1..3     : Stage-2 Bootloader (linked at 0xF800, stack 0xFFE0)
  LBA 4..255   : MAYNIX 1.0 Kernel (linked at 0x0040, stack 0xFF00)
  LBA 256..    : MFS3 Persistent Hierarchical Filesystem Partition
```
1. **Stage-1 ROM (`boot/stage1_64.masm`, `boot/stage1_32.masm`)** loads at `0x0040`, verifies `MXBT` (`0x4D584254`), copies Stage-2 into `0xF800`, and jumps to `0xF800`.
2. **Stage-2 (`boot/stage2.c`)** probes arch (`64`/`32`), `core_count`, and hardware tiles, writes `boot_info_t` (`MXBI` = `0x4D584249`) to `SHRAM[0x0000..0x000D]`, loads the kernel into `0x0040..`, and transfers control. The kernel then enumerates the authoritative `MSYS` descriptor table in shared System Control Tile `0x380`.

MAYNIX uses compact portal 3 (`0xE60..0xE7F`) for System Control discovery
and per-core boot blocks. Resource-aware `MXR2` programs may set requirement
flag `2` to attach small hardware resources to portals `0..7` instead of
consuming large mux windows; mappings are restored after execution.

## Muxer Window & Memory Bank Map (`include/maynix/hw.h`, `kernel/vmm.h`)
Window size `WIN_SIZE` is architecture-scaled:
- **MAYN64 (`__MAYN64__`)**: `WIN_SIZE = 0x100000` (**1Mw = 8 MB/window**, 9Mw mapped space `0x000000..0x8FFFFF`, default `LRAM = 256Kw/core`, default `SHRAM = 16Mw`)
- **MAYN32 (`__MAYN32__`)**: `WIN_SIZE = 0x80000` (**512Kw = 2 MB/window**, 4.5Mw mapped space `0x000000..0x47FFFF`, default `LRAM = 64Kw/core`, default `SHRAM = 2Mw`)

| Window | MAYN64 Base | MAYN32 Base | Tile | Pinned | Purpose |
|---|---|---|---|---|---|
| Win 0 | `0x100000` | `0x080000` | `0x100` (SHRAM) | YES | `boot_info_t`, Syscall ABI (`+0x10..0x12`), SMP jobs, Spinlock (`+0xFFFF`) |
| Win 1 | `0x200000` | `0x100000` | `0x200` (MBOX0) | YES | Multi-core worker dispatch |
| Win 2 | `0x300000` | `0x180000` | Dynamic | NO | Driver scratch (`DMA`, `DIV`, `FPU`, System Control, `MBOX1`) |
| Win 3 | `0x400000` | `0x200000` | `0x400` (BLK) | YES | Block Disk controller |
| Win 4 | `0x500000` | `0x280000` | `0x100` (SHRAM) | YES | Banked MFS3 LRU block cache (`SHRAM + 0x2000`) |
| Win 5 | `0x600000` | `0x300000` | `0x100` (SHRAM) | NO | User/Process Bank Window A (`MEX2` code/data, `bank_map(0, b)`) |
| Win 6 | `0x700000` | `0x380000` | `0x100` (SHRAM) | NO | User/Process Bank Window B (per-process stack, `bank_map(1, b)`) |
| Win 7 | `0x800000` | `0x400000` | `0x800`/`0x900` | NO | Framebuffer Blitter / PS/2 Input |

### Architecture-Scaled Process Table, Stacks & User Banks
| Subsystem | MAYN64 (`__MAYN64__`) | MAYN32 (`__MAYN32__`) |
|---|---|---|
| Max Processes (`MAX_PROCS`) | **1,024** (SHRAM PCBs @ `0x10000`, 0 LRAM) | **32** (SHRAM PCBs @ `0x10000`; 4-slot LRAM fallback on 64Kw) |
| Per-Process SHRAM Stack | **4Kw (32 KB)** on `>=8Mw` (`1Kw` on `1.25..8Mw`) | **4Kw (16 KB)** on `>=1.25Mw` (`512w` on `256Kw`) |
| Isolated `MEX2` Slots | **64** × **128Kw (1 MB)** on `>=8Mw` (`64Kw` on `1.25..8Mw`) | **8** × **64Kw (256 KB)** on `>=1.25Mw` (`16Kw` on `256Kw`) |
| VMM User Banks (`bank_alloc`) | **64 banks** (`VMM_BANK_WORDS = 64Kw` = 512 KB) | **32 banks** (`VMM_BANK_WORDS = 16Kw` = 64 KB) |
| Max GUI Windows (`WM_MAX_WINS`) | **64** | **4** |

## MEXE / MEX2 Loading & Execution
- **MEXE** (`0x4D455845`): Small CLI binaries loaded into LRAM `g_exec_buf[]`.
- **MEX2** (`0x4D455832`): Large standalone graphical apps and games linked at `USER_WIN_A_BASE` (`0x600000` on MAYN64, `0x300000` on MAYN32), loaded into isolated SHRAM process slots and preemptively context-switched via timer IRQs alongside their private `USER_WIN_B` stack bank.
- **MXR2** (`0x4D585232`): Backward-compatible extended executable with typed hardware-resource requirements. The kernel matches class/capability/count constraints against System Control descriptors, leases exclusive instances atomically in SHRAM, maps them into declared or automatic user windows, and restores mappings and leases on return.
