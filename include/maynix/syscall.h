#ifndef MAYNIX_SYSCALL_H
#define MAYNIX_SYSCALL_H

/* ============================================================================
 * MAYNIX POSIX-like System Call Numbers & Constants
 * ============================================================================ */

#define STDIN_FILENO   0
#define STDOUT_FILENO  1
#define STDERR_FILENO  2

/* Open flags */
#define O_RDONLY       0
#define O_WRONLY       1
#define O_RDWR         2
#define O_CREAT        4
#define O_TRUNC        8
#define O_APPEND       16

/* File types (inode mode) */
#define FT_FREE        0
#define FT_FILE        1
#define FT_DIR         2
#define FT_DEV         3
#define FT_BIN         4

/* Syscall numbers */
#define SYS_EXIT       1
#define SYS_READ       2
#define SYS_WRITE      3
#define SYS_OPEN       4
#define SYS_CLOSE      5
#define SYS_UNLINK     6
#define SYS_MKDIR      7
#define SYS_CHDIR      8
#define SYS_GETPID     9
#define SYS_TICKS      10
#define SYS_PUTINT     11
#define SYS_PUTS       12
#define SYS_PUTC       13
#define SYS_GETC       14
#define SYS_SYNC       15
#define SYS_BANK_ALLOC 16
#define SYS_BANK_FREE  17
#define SYS_BANK_MAP   18
#define SYS_SDIV       19
#define SYS_SMOD       20
#define SYS_STAT       21
#define SYS_READDIR    22
#define SYS_GETCWD     23
#define SYS_ARGC       24
#define SYS_ARGV       25
#define SYS_SYSINFO    29
#define SYS_RENAME     30
#define SYS_MFS_READ   31
#define SYS_GFX        32
#define SYS_LSEEK      33
#define SYS_RES_REQ    34
#define SYS_RES_REL    35
#define SYS_DUP        36
#define SYS_DUP2       37
#define SYS_PIPE       38
#define SYS_WM         39
#define SYS_SH_EXEC    40
#define SYS_GETENV     41
#define SYS_SETENV     42
#define SYS_UNSETENV   43
#define SYS_ENV_AT     44
#define SYS_SPAWN      45
#define SYS_WAITPID    46
#define SYS_KILL       47
#define SYS_PROC_INFO  48
#define SYS_HALT       49
#define SYS_MOUNT      50
#define SYS_ISATTY     51
#define SYS_TTY_CTL    52

#define SPAWN_FG       0
#define SPAWN_BG       1
#define WNOHANG        1

#define SEEK_SET       0
#define SEEK_CUR       1
#define SEEK_END       2

typedef struct {
    int type;
    int size;
    int ino;
} mstat_t;

typedef struct {
    int pid;
    int core;
    int state;
    int rc;
    char name[16];
} procinfo_t;

#endif
