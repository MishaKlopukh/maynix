# MAYNIX 1.0 Syscall ABI & MEXE Format

## Fixed Kernel Syscall ABI Table (`SHRAM_BASE + 0x0010..0x0012`)
| MAYN64 Address | MAYN32 Address | Constant | Value |
|---|---|---|---|
| `0x100010` | `0x80010` | `MAYNIX_ABI_MAGIC_ADDR` | `0x4D584142` (`"MXAB"`) |
| `0x1000000000011` | `0x100011` | `MAYNIX_ABI_SYS_ADDR` | Address of `ksys_dispatch(num, a0, a1, a2)` |
| `0x100012` | `0x80012` | `MAYNIX_ABI_ARCH_ADDR` | `64` or `32` |

### Syscall Table
| # | Name | Signature | Description |
|---|---|---|---|
| `2` | `SYS_READ` | `(fd, buf, len)` | Read from active stdin/pipe/file |
| `3` | `SYS_WRITE` | `(fd, buf, len)` | Write to active stdout/pipe/file |
| `6` | `SYS_UNLINK` | `(path)` | Delete file or empty directory |
| `7` | `SYS_MKDIR` | `(path)` | Create directory |
| `9` | `SYS_GETPID` | `()` | Return current PID |
| `10` | `SYS_TICKS` | `()` | Return hardware cycle counter |
| `11` | `SYS_PUTINT` | `(val)` | Print signed integer to stdout |
| `12` | `SYS_PUTS` | `(str)` | Print string to stdout |
| `13` | `SYS_PUTC` | `(ch)` | Print single char to stdout |
| `14` | `SYS_GETC` | `()` | Read single char from stdin/pipe |
| `15` | `SYS_SYNC` | `()` | Flush MFS3 to Block Disk |
| `16` | `SYS_BANK_ALLOC` | `()` | Provision a user memory bank (`64Kw` on MAYN64, `16Kw` on MAYN32) |
| `17` | `SYS_BANK_FREE` | `(bank_id)` | Release a provisioned memory bank |
| `18` | `SYS_BANK_MAP` | `(slot, bank_id)` | Map `bank_id` into User Window A (`0x6000000000000`/`0x600000`) or B (`0x7000000000000`/`0x700000`) |
| `19` | `SYS_SDIV` | `(a, b)` | Hardware signed division (`Tile 0x600`) |
| `20` | `SYS_SMOD` | `(a, b)` | Hardware signed modulo (`Tile 0x600`) |
