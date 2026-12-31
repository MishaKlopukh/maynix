# MAYNIX 1.0 Architecture

## 2-Stage Cold Boot Flow
```
Block Disk (maynix64.img / maynix32.img)
  LBA 0        : MXBT Boot Superblock (stage2 LBA/size/entry, kernel LBA/size/entry, MFS LBA=256)
  LBA 1..N     : Stage-2 Bootloader (linked at 0xF800, stack 0xFFE0)
  LBA N+1..255 : Kernel area (actual start and size in MXBT)
  LBA 256..    : MFS3 Persistent Hierarchical Filesystem Partition
```
1. **Stage-1 ROM (`boot/stage1_64.masm`, `boot/stage1_32.masm`)** loads at `0x0040`, verifies `MXBT` (`0x4D584254`), copies Stage-2 into `0xF800`, and jumps to `0xF800`.
2. **Stage-2 (`boot/stage2.c`)** probes arch (`64`/`32`), `core_count`, and hardware tiles, writes `boot_info_t` (`MXBI` = `0x4D584249`) to `SHRAM[0x0000..0x000D]`, loads the kernel into `0x0040..`, and transfers control. The kernel then enumerates the authoritative `MSYS` descriptor table in shared System Control Tile `0x380`.

MAYNIX uses compact portal 3 (`0xE60..0xE7F`) for System Control discovery
and per-core boot blocks. Resource-aware `MXR2` programs may set requirement
flag `2` to attach small hardware resources to portals `0..7` instead of
consuming large mux windows; mappings are restored after execution.

## DMA transfers

Stage 2 checks the MSYS descriptors for copy and local RAM support before
copying the disk buffer into core 0. It skips the MMIO words, the portal
page, and the loader. Each sector must finish before the single block
buffer can be reused.

The four-core emulator and Verilator profiles use three controllers. The
kernel launches one local RAM copy per secondary core in batches and releases
each core from reset after its copy completes. Hardware with fewer controllers
uses smaller batches. MFS3 uses DMA for sector transfers and executable
payload chunks of at least 64 words in mapped shared RAM slots.

Kernel transfers, resource manifests, and explicit leases share a pool of
up to eight controllers. The driver saves and restores portal 4. Boot and
filesystem copies fall back to CPU moves when no suitable unit is available.
Explicit bank DMA calls return an error in that case.

Run `make test-dma` with the updated Mayn2 emulator to check boot, leasing,
disk I/O under contention, and bank transfers with 0, 1, 2, 3, and 8
controllers on both word sizes.

## Muxer Window & Memory Bank Map (`include/maynix/hw.h`, `kernel/vmm.h`)
Window size `WIN_SIZE` is architecture-scaled:
- **MAYN64 (`__MAYN64__`)**: `WIN_SIZE = 0x1000000000000` (48-bit word offset).
- **MAYN32 (`__MAYN32__`)**: `WIN_SIZE = 0x100000` (20-bit word offset).

| Window | MAYN64 Base | MAYN32 Base | Tile | Pinned | Purpose |
|---|---|---|---|---|---|
| Win 0 | `0x1000000000000` | `0x100000` | `0x100` (SHRAM) | YES | Boot info, syscall ABI, SMP jobs and lock (`+0xFFFF`) |
| Win 1 | `0x2000000000000` | `0x200000` | `0x200` (MBOX0) | YES | Multi-core worker dispatch |
| Win 2 | `0x3000000000000` | `0x300000` | Dynamic | NO | Driver scratch |
| Win 3 | `0x4000000000000` | `0x400000` | `0x400` (BLK) | YES | Block device |
| Win 4 | `0x5000000000000` | `0x500000` | `0x100` (SHRAM) | YES | MFS3+ cache at SHRAM offset `0x3000` |
| Win 5 | `0x6000000000000` | `0x600000` | `0x100` (SHRAM) | NO | User code/data |
| Win 6 | `0x7000000000000` | `0x700000` | `0x100` (SHRAM) | NO | User stack |
| Win 7 | `0x8000000000000` | `0x800000` | `0x800`/`0x900` | NO | Graphics / input |

Shared RAM control regions below `0x20000` include the following.

| Word offsets | Contents |
| --- | --- |
| `0x00200..0x003FF` | MFS3 index on machines with at least `0x140000` shared words. Smaller machines store preemptive task arguments here and keep the index in local RAM. |
| `0x0FF00..0x0FFEA` | 235 process exit statuses, between the last cache slot and the lock |
| `0x18000..0x1BFFF` | Eight kernel pipe buffers |
| `0x1C000..0x1CFFF` | Eight spawn argument buffers |
| `0x1D000..0x1DBFF` | Large preemptive task arguments and SMP task contexts |
| `0x1DC00..0x1DE7F` | 235 PID and parent pairs, followed by the next synthetic PID |
| `0x1DE80..0x1DFFF` | Executable slots, staging and bank ownership, core 0 request mailbox |
| `0x1E000..0x1EFFF` | Four PTY buffers |
| `0x1F000..0x1FFFF` | Window manager state |

MFS3 uses 64 hash buckets to find cached blocks. A circular doubly linked list keeps the least recently used slot at its head. Replacement writes back a dirty victim before reusing its slot. The on-disk format is unchanged. Run `make test-mfs` to measure single-core boot and command ticks and check eviction, remount, and block reuse on private images for both architectures.

On compact systems with less than 256K shared words, the cache uses 80 slots (`0x3000..0x7FFF`) and up to seven 4K-word user banks occupy `0x8000..0xEFFF`; MEX2 execution is disabled there. Larger systems use 207 cache slots (`0x3000..0xFEFF`). The 512-inode MFS3+ table occupies `0x1000..0x2FFF` (`32` disk sectors, `data_start=35`) with packed `mode`/`uid`/`gid` metadata, symlinks, named FIFOs, sparse reads, `ftruncate`, and superblock clean flag + checksum (`fsck`). The lock remains at `0xFFFF`. From 256K to 1.25M words, the top `0x8000` words hold worker images and the preceding `0x10000` words hold 4K-word banks. From 1.25M to 16M words, the top `0x20000` words hold worker images and the preceding `0x20000` words hold architecture-sized banks. Executable slots end before the bank pool.

### Architecture-Scaled Process Table, Stacks & User Banks
| Subsystem | MAYN64 (`__MAYN64__`) | MAYN32 (`__MAYN32__`) |
|---|---|---|
| Max Processes (`MAX_PROCS`) | **1,024** (SHRAM PCBs @ `0x10000`, 0 LRAM) | **32** (SHRAM PCBs @ `0x10000`; 4-slot LRAM fallback on 64Kw) |
| Per-Process SHRAM Stack | **4Kw (32 KB)** on `>=8Mw` (`1Kw` on `1.25..8Mw`) | **4Kw (16 KB)** on `>=1.25Mw` (`512w` on `256Kw`) |
| Isolated `MEX2` Slots | **9** × **1Mw (8 MB)** on `>=16Mw` (`128Kw` on `8..16Mw`) | **8** × **128Kw (512 KB)** on `2Mw` (`slots 2..7` @ `0x100000..0x1BFFFF`) |
| VMM User Banks (`bank_alloc`) | **64 banks** (`VMM_BANK_WORDS = 64Kw` = 512 KB) | **32 banks** (`VMM_BANK_WORDS = 16Kw` = 64 KB) |
| Max GUI Windows (`WM_MAX_WINS`) | **64** (userspace `<libc/wm.h>` + `/bin/wm`) | **64** (userspace `<libc/wm.h>` + `/bin/wm`) |

## MEXE / MEX2 Loading & Execution
- **MEXE** (`0x4D455845`): Small CLI binaries loaded into LRAM `g_exec_buf[]`.
- **MEX2** (`0x4D455832`): Standalone apps linked at `USER_WIN_A_BASE` (`0x6000000000000` on MAYN64, `0x600000` on MAYN32), loaded into SHRAM process slots.
- **MXR2** (`0x4D585232`): Backward-compatible extended executable with typed hardware-resource requirements. The kernel matches class/capability/count constraints against System Control descriptors, leases exclusive instances atomically in SHRAM, maps them into declared or automatic user windows, and restores mappings and leases on return.
