# MAYNIX Architecture

MAYNIX is organized into four clean layers:

```
┌────────────────────────────────────────────────────────────────────┐
│  Userland: sh (pipes, >, >>, <, PATH) + coreutils + MEXE /bin/*   │
├────────────────────────────────────────────────────────────────────┤
│  Self-Hosting Toolchain: cc (C -> MEXE64/32), as (ASM -> MEXE)    │
├────────────────────────────────────────────────────────────────────┤
│  Kernel: Syscall ABI | MFS (Inodes + Disk) | FD/Pipes | Scheduler │
├────────────────────────────────────────────────────────────────────┤
│  MAYN Hardware: Core 0..N | SHRAM | MBOX | BLK (0x400) | INTC     │
└────────────────────────────────────────────────────────────────────┘
```

## Directory Layout
- `include/maynix/` — Hardware constants (`hw.h`), syscall numbers (`syscall.h`), executable header (`exec.h`).
- `include/libc/` — Kernel/user string & character helpers (`string.h`).
- `kernel/` — Coalescing heap (`kmem.h`), hierarchical MFS + block disk (`fs.h`), FD/pipe I/O (`io.h`), preemptive scheduler (`proc.h`), syscall dispatcher & MEXE loader (`syscall.h`), and boot entry (`main.c`).
- `toolchain/` — On-chip native C compiler (`cc.h`) and 2-pass native assembler (`as.h`).
- `user/` — Unix coreutils (`coreutils.h`) and pipeline shell (`sh.h`).

## Hardware Window Map
| Window | Base Address | Tile | Purpose |
|---|---|---|---|
| Window 0 | `0x10000` | `0x100` (SHRAM) | Shared SRAM + Fixed Syscall ABI table (`0x10010`) |
| Window 1 | `0x20000` | `0x200` (MBOX0) | Multi-core worker dispatch & shutdown |
| Window 2 | `0x30000` | Dynamic | Core Control (`0x380+k`), DMA, DIV, FPU scratch |
| Window 3 | `0x40000` | `0x400` (BLK) | Persistent Block Disk for MFS (`sync` / `mount`) |

## MFS (MAYNIX File System)
- **Inodes**: 32 inodes (`g_inodes[]`), inode `0` is root `/`. Each inode stores `type` (`FT_FILE`, `FT_DIR`, `FT_DEV`, `FT_BIN`), `parent`, `size`, `slot`, and `name[16]`.
- **Data Pool**: 20 data slots × 240 words (`g_slot_data[]`), allocated only to files and binaries (directories consume 0 data slots).
- **Disk Format (`MFS1`, magic `0x4D465331`)**:
  - Sector 0: `[magic, active_inode_count]`
  - Sectors `1..N`: `[inode_id, type, parent, size, name[0..15], payload[0..size-1]]`
  - Both text files (`FT_FILE`) and compiled native binaries (`FT_BIN`) survive `sync` → reboot → `mount`.

## Preemptive Multitasking (`kernel/proc.h`)
- 4-process PCB table (`PID 0` = `init`, `PID 1..3` = spawned processes), each with a private 128-word stack.
- Dedicated 64-word ISR stack (`g_isr_stack`).
- `_mx_preempt_isr` saves all 9 live registers (`RA`, `RB`, `RC`, `SP`, `FP`, `RP`, `ALU_A`, `ALU_B`, `IP`), invokes `sched_tick()` (round-robin `& 3`), acknowledges `INT_PEND`, restores the selected PCB, and executes an atomic `RP`-preserving return via `INT_RETI` (`0x3E`).
