# MAYNIX Userland (`sh` & Coreutils)

## Unix Shell (`sh`)
- **Pipelines**: Up to 6 stages (`ls /bin | grep h | wc`, `hello | wc`)
- **Redirection**: Output truncate (`>`), output append (`>>`), input (`<`), and `/dev/null`
- **PATH Lookup**: Any command not matching a built-in is checked as a direct path first, then in `/bin/<cmd>`
- **Exit Status**: `echo $?` prints the exit code of the previous command or MEXE binary

## Coreutils Reference
| Command | Usage | Description |
|---|---|---|
| `ls` | `ls [path]` | List directory entries (`d` dir, `-` file, `x` MEXE binary, `c` device) |
| `cat` | `cat [file]` | Print file or piped stdin to stdout |
| `echo` | `echo [args...]` | Print arguments (expands `$?`) |
| `pwd` / `cd` | `pwd`, `cd [dir]` | Print or change working directory |
| `mkdir` / `rm` | `mkdir <d>`, `rm <p>` | Create directory or remove file / empty directory |
| `cp` / `touch` | `cp <s> <d>`, `touch <f>` | Copy file/binary or create empty file |
| `wc` | `wc [file]` | Count lines, words, and characters (file or piped stdin) |
| `grep` | `grep <pat> [file]` | Print lines matching `<pat>` (file or piped stdin) |
| `cc` | `cc <src.c> [-o <out>]` | Compile C source to native `MEXE` binary |
| `as` | `as <src.s> [-o <out>]` | Assemble MAYN assembly to native `MEXE` binary |
| `preempt` / `ps` | `preempt`, `ps` | Run preemptive C threads and inspect process table |
| `uname` / `cores` | `uname`, `cores` | Print kernel architecture and inspect all SoC cores |
| `free` / `df` | `free`, `df` | Display kernel heap and MFS inode/block usage |
| `sync` / `mount` | `sync`, `mount` | Persist or restore MFS to/from Block Disk (`Tile 0x400`) |
| `halt` | `halt` | Shut down worker cores and halt Core 0 |
