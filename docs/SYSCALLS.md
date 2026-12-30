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
| `36` | `SYS_DUP` | `(oldfd)` | Duplicate file descriptor (with pipe refcounting) |
| `37` | `SYS_DUP2` | `(oldfd, newfd)` | Redirect `newfd` to `oldfd` (closes existing `newfd` first) |
| `38` | `SYS_PIPE` | `(fds[2])` | Create refcounted SHRAM pipe (`0x18000..0x1BFFF`, 8×2048w) |
| `40` | `SYS_SH_EXEC` | `(cmd)` | Stage `cmd` and invoke `/bin/sh -c <cmd>` |
| `41..44` | `SYS_*ENV` | `getenv`/`setenv`/`unsetenv`/`env_at` | Kernel environment variable store |
| `45` | `SYS_SPAWN` | `(path, argv, flags)` | Spawn `FT_BIN` (`SPAWN_FG=0`, `SPAWN_BG=1`, `SPAWN_PREEMPT=2`) using SHRAM argv staging |
| `46` | `SYS_WAITPID` | `(pid, status*, opts)` | Reap finished child or SMP task (`WNOHANG=1`) |
| `47` | `SYS_KILL` | `(pid, sig)` | Signal/probe PCB or queued SMP task (`sig=0` probes existence) |
| `48` | `SYS_PROC_INFO` | `(idx, procinfo_t*)` | Enumerate `init`, active `MEX2` slots, PCBs, and SMP tasks |
| `49` | `SYS_HALT` | `()` | Shutdown SMP AP cores and halt the machine |
| `50` | `SYS_MOUNT` | `()` | Mount MFS3 filesystem from block disk |
| `51` | `SYS_ISATTY` | `(fd)` | Return 1 if `fd` refers to console/TTY |
| `52` | `SYS_TTY_CTL` | `(op, arg)` | `op=0`: read UART status (bit0=rx, bit1=host TTY); `op=1`: toggle raw mode |
| `53` | `SYS_KSTAT` | `(op, a1, a2)` | Kernel status & IRQ control (`CORE_INFO`, `MEM_INFO`, `PREEMPT_ACTIVE`, `IRQ_MASK`, `IRQ_UNMASK`) |
| `54` | `SYS_DMA` | `(op, dst\|words, src_or_val)` | DMA bank fill (`op=0`) or bank-to-bank copy (`op=1`) |
| `55` | `SYS_FPU` | `(op, a, b)` | Hardware FPU (`ITOF`, `FTOI`, `ADD`, `SUB`, `MUL`, `DIV`) |
| `56` | `SYS_THREAD` | `(op, a1, a2)` | Preemptive userspace thread spawn (`op=0`) and run (`op=1`) |
| `57` | `SYS_SMP_JOB` | `(op, req\|slot, out*)` | Spawn userspace function on AP cores (`SMP_KIND_USER_FN`) and wait |
| `58` | `SYS_PTY` | `(op, a1, a2)` | Pseudo-terminal open/size/avail (`PTY_OP_*`) |
| `59` | `SYS_SYMLINK` | `(target, linkpath)` | Create symbolic link (`FT_SYMLINK`) |
| `60` | `SYS_READLINK` | `(path, buf, cap)` | Read symbolic link target |
| `61` | `SYS_LSTAT` | `(path, mstat_t*)` | Stat path without following final symlink (includes `mode`/`uid`/`gid`) |
| `62` | `SYS_CHMOD` | `(path, mode)` | Update inode permission bits (12-bit octal mode) |
| `63` | `SYS_CHOWN` | `(path, uid, gid)` | Update inode owner UID/GID |
| `64` | `SYS_FTRUNCATE` | `(fd, length)` | Truncate or extend open file |
| `65` | `SYS_MKFIFO` | `(path)` | Create named pipe (`FT_FIFO`) |
| `66` | `SYS_FSCTL` | `(op, arg, 0)` | MFS3+ check/repair/dirty-state (`FSCTL_FSCK_CHECK`/`REPAIR`/`STAT_CACHE`) |
| `67` | `SYS_SLEEP` | `(cycles)` | Sleep task via `PROC_SLEEPING` + `MMIO_INT_TRIG` (interruptible by signal) |
| `68` | `SYS_YIELD` | `()` | Voluntary reschedule via `MMIO_INT_TRIG` |
| `69` | `SYS_SIGNAL` | `(sig, handler)` | Install signal handler (`SIG_DFL`/`SIG_IGN`/fn) |
| `70` | `SYS_SIGMASK` | `(how, mask)` | Update blocked signal mask (`SIG_BLOCK`/`UNBLOCK`/`SETMASK`) |
| `71` | `SYS_NICE` | `(pid, prio)` | Set task scheduling priority (`0=HIGH`, `1=NORMAL`, `2=LOW`) |
| `72` | `SYS_SHM` | `(op, a1, a2)` | Shared-memory bank segments (`SHM_OP_OPEN`/`ATTACH`/`DETACH`/`UNLINK`) |
| `77` | `SYS_NET` | `(op, a1, a2)` | IPv4 configuration, DNS, TCP/UDP sockets and receive polling |
| `78` | `SYS_DEBUG` | `(op, a1, a2)` | Native foreground debugger transport (`DEBUG_EXEC`/`READ`/`WRITE` in `maynix/debug.h`) |
| `79` | `SYS_GETRANDOM` | `(buf, len, 0)` | Up to 4096 cryptographic random bytes from a healthy RNG tile; returns len or -1 |

Remote-terminal extensions add `NET_OP_AVAIL` (TCP receive bytes, idle 0,
EOF -1, invalid/non-TCP -2), `NET_OP_CLOEXEC` (exclude a socket from spawn),
and `PTY_OP_EOF` (drain pending PTY input then return EOF to the slave).
See [remote terminals and RNG](REMOTE.md) for the native client/server setup.

`DEBUG_EXEC` takes a `debug_request_t*` in `a1` and zero in `a2`. It launches the normal foreground executable with pinned arguments, invokes the monitor on a separate stack when a software breakpoint or fault stops the CPU, and returns a child PID for `waitpid` after exit. The monitor receives the saved `debug_frame_t` and returns `DEBUG_RESUME` or `DEBUG_QUIT`. `DEBUG_READ` takes a target word address and output pointer; `DEBUG_WRITE` takes an address and word value. These operations access the stopped target's mappings. The initial transport supports core 0 with preemptive scheduling inactive; see `mdb(1)` for its limits.
