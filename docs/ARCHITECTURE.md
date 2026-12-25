# MAYNIX 1.0 Architecture

## 2-Stage Cold Boot Flow
```
Block Disk (maynix64.img / maynix32.img)
  LBA 0        : MXBT Boot Superblock (stage2 LBA/size/entry, kernel LBA/size/entry, MFS LBA=200)
  LBA 1..3     : Stage-2 Bootloader (linked at 0xC000, stack 0xFC00)
  LBA 4..145   : MAYNIX 1.0 Kernel (linked at 0x0040, stack 0xF000)
  LBA 200..511 : MFS2 Persistent Hierarchical Filesystem Partition
```
1. **Stage-1 ROM (`boot/stage1.masm`)** loads at `0x0040`, verifies `MXBT` (`0x4D584254`), copies Stage-2 into `0xC000`, and jumps to `0xC000`.
2. **Stage-2 (`boot/stage2.c`)** probes arch (`64`/`32`), `core_count`, and hardware tiles (`SHRAM`, `BLK`, `DMA`, `DIV`, `FPU`, `FB`, `PS2`, `CoreCtrl`), writes `boot_info_t` (`MXBI` = `0x4D584249`) to `SHRAM[0x0000..0x0007]`, loads the kernel into `0x0040..`, and transfers control.

## Muxer Window & Memory Bank Map (`kernel/vmm.h`)
| Window | Base | Tile | Offset | Pinned | Purpose |
|---|---|---|---|---|---|
| Win 0 | `0x10000` | `0x100` (SHRAM) | `0x0000` | YES | `boot_info_t`, Syscall ABI (`0x10010`), SMP jobs, Spinlock (`0x1FFFF`) |
| Win 1 | `0x20000` | `0x200` (MBOX0) | `0x0000` | YES | Multi-core worker dispatch |
| Win 2 | `0x30000` | Dynamic | `0x0000` | NO | Driver scratch (`DMA`, `DIV`, `FPU`, `CoreCtrl`, `MBOX1`) |
| Win 3 | `0x40000` | `0x400` (BLK) | `0x0000` | YES | Block Disk controller |
| Win 4 | `0x50000` | `0x100` (SHRAM) | `0x2000..0x7000` | YES | Banked MFS2 storage window (Banks 2..7) |
| Win 5 | `0x60000` | `0x100` (SHRAM) | Dynamic | NO | User/Process Bank Window A (`bank_map(0, b)`) |
| Win 6 | `0x70000` | `0x100` (SHRAM) | Dynamic | NO | User/Process Bank Window B (`bank_map(1, b)`) |
| Win 7 | `0x80000` | `0x800`/`0x900` | `0x0000` | NO | Framebuffer Blitter / PS/2 Input |

### 16 × 4K-Word Hardware Memory Banks
- **Banks 0..1 (`K`)**: Reserved for kernel ABI, BootInfo, SMP queues, and scratch.
- **Banks 2..7 (`F`)**: MFS2 file/binary payload pool (`48 slots × 512 words = 24,576 words`), consuming **0 words** of private LRAM.
- **Banks 8..15 (`.` / `U`)**: 8 dynamically provisionable user memory banks (`32K words`), allocated via `bank_alloc()` and mapped via `bank_map(slot, bank_id)`.

## MEXE Loading & Execution
Every MEXE binary is linked for the fixed LRAM execution buffer `g_exec_buf[512]`. When executed, `mexe_exec()` copies the binary from banked MFS2 into `g_exec_buf[]` and calls `g_exec_buf + entry_off`. This guarantees 1-cycle zero-wait-state instruction fetch AND slot-independent persistence across `sync` → reboot → `mount`.
