# MAYNIX 1.0 Userland (`/bin/sh`, Coreutils & System Tools)

## Standalone Userspace Shell (`/bin/sh`, `sh/*.c`)
`/bin/sh` is a standalone `MEX2` executable compiled with `mcc` (zero shell, zero coreutils, zero window manager, and zero libc/syscalls code in the kernel; `kernel/main.c` boots `/bin/sh` directly as `init`). All CLI tools, admin tools, benchmarks, `vi`, `dis`, and `wm` (`/bin/wm`, `/bin/gui`) are standalone `MEX2` executables on MFS3, and the Window Manager runs entirely in userspace via `<libc/wm.h>` on both MAYN64 and MAYN32.

- **Scripting:** `if`/`elif`/`else`/`fi`, `for`, `while`, `until`, `case`/`esac`, `break`/`continue`, functions with `local`/`return`, positional params (`$0..$9`, `$#`, `$@`, `$*`, `shift`), `test`/`[`, `eval`, `source`/`.`, `#!/bin/sh` scripts, `sh -c`, subshells `( ... )`, brace groups `{ ...; }`, `set -e/-x/--`
- **Expansions & Redirection:** `;`, `&&`, `||`, `!`, multi-stage pipelines (`|`), `<`, `>`, `>>`, `2>`, `2>>`, `2>&1`, `>&2`, `&>`, `<<<`, `<<EOF`/`<<-EOF`, single/double quotes & escapes, `$((...))` arithmetic, `$(...)`/`` `...` `` command substitution, `${VAR:-/:=/:+/#/%}` parameter expansion, tilde `~`, globbing (`*`, `?`, `[...]`) via `opendir`/`readdir` + `fnmatch`
- **Interactive Ergonomics:** raw TTY line editing (arrow keys, Home/End, Ctrl-A/E/K/U/W/L/C/D, Backspace/Delete), 64-entry history (`history`, `!!`, `!n`), Tab completion for commands and paths, `alias`/`unalias`, `/etc/profile`
- **Jobs & SMP Backgrounding:** `&`, `jobs`, `wait [pid|%job]`, `kill`, `$!`

## POSIX `libc` Headers (`include/libc/`, `libc/posix.c`)
`stdio.h` (`dprintf`), `stdlib.h` (`realloc`, `strdup`, `strndup`), `unistd.h` (`spawn`, `waitpid`, `kill`, `proc_info`, `isatty`, `tty_ctl`, `mount_fs`, `sys_halt`, `exit`), `errno.h`, `wait.h`, `signal.h`, `fcntl.h`, `dirent.h`, `fnmatch.h`

## Command Reference
| Category | Commands |
|---|---|
| **Shell Builtins** | `cd`, `pwd`, `echo`, `printf`, `export`, `unset`, `env`, `set`, `local`, `shift`, `return`, `break`, `continue`, `exit`, `true`, `false`, `:`, `test`/`[`, `eval`, `source`/`.`, `alias`, `unalias`, `type`, `which`, `read`, `jobs`, `wait`, `kill`, `history`, `sync`, `mount`, `uptime`, `help`, `halt`/`poweroff` |
| **Files & Directories** | `ls`, `cat`, `head`, `tail`, `cp`, `mv`, `rm`, `mkdir`, `touch`, `stat`, `hexdump`, `diff`, `sort`, `uniq`, `vi` |
| **Text & Filters** | `wc`, `grep` |
| **Self-Hosting Toolchain** | `cc`, `as`, `ld`, `dis`, `mdb` |
| **Memory & Resource Provisioning** | `lsmem` (windows & arch-scaled user banks: 64×64Kw on MAYN64, 32×16Kw on MAYN32), `lstiles`, `lshw`, `free`, `df` |
| **Multiprocessor & Kernel** | `uname`, `dmesg`, `ps`, `preempt`, `cores`, `smpbench`, `schedtest` |
| **Hardware Drivers & GUI** | `hwbench` (DMA bank-copy + DIV + FPU), `wm`, `mde`, `term`, `calc`, `edit`, `files`, `browser`, `sysmon` |
| **Networking** | `ifconfig`, `arp`, `ping`, `nc`, `httpget`, `curl`, `nettest`, `telnet`, `telnetd`, `ssh`, `sshd` |

## Graphical web browser

Run `browser` or choose **APPS > Web Browser** in MDE. The resizable browser supports basic HTML, clickable relative links, local files, HTTP, an address bar (Ctrl+L), eight-entry back/forward history, reload, and keyboard scrolling. Try `browser http://10.0.2.3/` for the emulator's virtual HTTP server or `browser file:///etc/browser.html` for the local guide. `browser -d [URL]` renders one frame and prints extracted text for testing. Pages are limited to 8191 characters and 16 links; HTTPS, CSS, JavaScript, images, forms, encoded HTTP responses, and automatic redirects are unsupported. Loads use the kernel's blocking DNS/TCP timeouts. See `man browser`.

## Instruction debugger

`mdb /tmp/program [args ...]` starts a native foreground MEX2 program under kernel breakpoint control. The target executes on the CPU with its normal memory, devices and syscalls. Use `s` to step, `c` to continue, `b +68` to break at image offset 68, `r` for saved CPU registers, `x`/`w` for target memory and `u` to disassemble. Software interrupts save and restore the native context; single stepping uses a displaced instruction executed by the CPU. `h` lists commands; `man mdb` describes commands and current limits, including core-0 foreground sessions and no process attachment yet.
