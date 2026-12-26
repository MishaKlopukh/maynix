# MAYNIX 1.0 Userland (`sh`, Coreutils & System Tools)

## Shell (`sh`)
- Multi-stage pipelines (`hello | wc`, `ls /bin | grep h`)
- Redirection (`>`, `>>`, `<`, `/dev/null`), quoted args, `$?` exit status, `/bin` PATH resolution

## Command Reference
| Category | Commands |
|---|---|
| **Files & Directories** | `ls`, `cat`, `head`, `cp`, `mv`, `rm`, `mkdir`, `touch`, `stat`, `pwd`, `cd` |
| **Text & Filters** | `echo`, `wc`, `grep` |
| **Self-Hosting Toolchain** | `cc [-O0\|-O2] <src.c> [-o <out>]`, `as <src.s> [-o <out>]`, `dis <bin>` |
| **Memory & Resource Provisioning** | `lsmem` (windows & arch-scaled user banks: 64×64Kw on MAYN64, 32×16Kw on MAYN32), `lstiles` (hardware tiles), `free`, `df` |
| **Multiprocessor & Kernel** | `uname`, `dmesg`, `uptime`, `ps`, `preempt`, `cores`, `smpbench` |
| **Hardware Drivers & GUI** | `hwbench` (DMA bank-copy + DIV + FPU), `gui` (2D Blitter dashboard), `sync`, `mount`, `halt` |
