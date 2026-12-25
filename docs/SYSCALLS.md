# MAYNIX Syscall ABI & MEXE Binary Format

## Fixed Kernel Syscall ABI Table
During boot (`ksys_init()`), the kernel writes a 3-word ABI descriptor into Shared SRAM (`Window 0`, `0x10010`):

| Address | Constant | Value |
|---|---|---|
| `0x10010` | `MAYNIX_ABI_MAGIC_ADDR` | `0x4D584142` (`"MXAB"`) |
| `0x10011` | `MAYNIX_ABI_SYS_ADDR` | Address of `ksys_dispatch(num, a0, a1, a2)` |
| `0x10012` | `MAYNIX_ABI_ARCH_ADDR` | `64` or `32` |

### Calling a Syscall from Native MEXE Code
1. Push 4 arguments left-to-right: `num`, `a0`, `a1`, `a2`.
2. Execute `#0x10011 ~> IP` (MAYN automatically saves the return address in `RP`).
3. Kernel executes `ksys_dispatch` and returns the result in `RA`.
4. Caller cleans up the stack (`SP + 4 ~> SP`).

### Syscall Table
| Number | Name | Signature | Description |
|---|---|---|---|
| `1` | `SYS_EXIT` | `(code)` | Exit status |
| `2` | `SYS_READ` | `(fd, buf, len)` | Read from active stdin/pipe/file |
| `3` | `SYS_WRITE` | `(fd, buf, len)` | Write to active stdout/pipe/file |
| `6` | `SYS_UNLINK` | `(path)` | Delete file or empty directory |
| `7` | `SYS_MKDIR` | `(path)` | Create directory |
| `9` | `SYS_GETPID` | `()` | Return current process ID |
| `10` | `SYS_TICKS` | `()` | Return hardware cycle counter |
| `11` | `SYS_PUTINT` | `(val)` | Print signed decimal integer to stdout |
| `12` | `SYS_PUTS` | `(str)` | Print NUL-terminated string to stdout |
| `13` | `SYS_PUTC` | `(ch)` | Print single character to stdout |
| `14` | `SYS_GETC` | `()` | Read single character from stdin/pipe |
| `15` | `SYS_SYNC` | `()` | Flush MFS to Block Disk (`Tile 0x400`) |

All console/stdout syscalls route through `kernel/io.h`, so compiled MEXE binaries automatically participate in shell pipelines (`hello | wc`) and redirection (`sum > /tmp/sum.out`).

## MEXE Executable Format (`include/maynix/exec.h`)
| Word | Field | Description |
|---|---|---|
| `0` | `magic` | `0x4D455845` (`"MEXE"`) |
| `1` | `arch` | `64` (MAYN64) or `32` (MAYN32) |
| `2` | `entry_off` | Word offset of entry point from code start |
| `3` | `code_words` | Length of code + embedded string pool in words |
| `4..` | `payload` | Native MAYN machine code + string literals |
