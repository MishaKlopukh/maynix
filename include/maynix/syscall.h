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
#define O_BYTES        32  /* read file contents as bytes */
#define O_WORDS        64  /* read file contents as machine words */

/* File types (inode mode) */
#define FT_FREE        0
#define FT_FILE        1
#define FT_DIR         2
#define FT_DEV         3
#define FT_BIN         4
#define FT_SYMLINK     5
#define FT_FIFO        6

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
#define SYS_GFX        32
#define SYS_LSEEK      33
#define SYS_RES_REQ    34
#define SYS_RES_REL    35
#define SYS_DUP        36
#define SYS_DUP2       37
#define SYS_PIPE       38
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
#define SYS_KSTAT      53
#define SYS_DMA        54
#define SYS_FPU        55
#define SYS_THREAD     56
#define SYS_SMP_JOB    57
#define SYS_PTY        58
#define SYS_SYMLINK    59
#define SYS_READLINK   60
#define SYS_LSTAT      61
#define SYS_CHMOD      62
#define SYS_CHOWN      63
#define SYS_FTRUNCATE  64
#define SYS_MKFIFO     65
#define SYS_FSCTL      66
#define SYS_SLEEP      67
#define SYS_YIELD      68
#define SYS_SIGNAL     69
#define SYS_SIGMASK    70
#define SYS_NICE       71
#define SYS_SHM        72
#define SYS_GETUID     73
#define SYS_SETUID     74
#define SYS_GETGID     75
#define SYS_SETGID     76
#define SYS_NET        77
#define SYS_DEBUG      78
#define SYS_GETRANDOM  79
#define SYS_RES_LIST   80
#define SYS_SERVICE    81

/* Network opcodes (SYS_NET) */
#define NET_OP_INFO      0
#define NET_OP_SET_CFG   1
#define NET_OP_ARP_LIST  2
#define NET_OP_PING      3
#define NET_OP_SOCKET    4
#define NET_OP_BIND      5
#define NET_OP_LISTEN    6
#define NET_OP_ACCEPT    7
#define NET_OP_CONNECT   8
#define NET_OP_SENDTO    9
#define NET_OP_RECVFROM  10
#define NET_OP_DNS       11
#define NET_OP_POLL      12
#define NET_OP_CLOSE     13
#define NET_OP_AVAIL     14
#define NET_OP_CLOEXEC   15

#define SOCK_DGRAM       1
#define SOCK_STREAM      2

typedef struct {
    int present;
    int link_up;
    int loopback;
    int mac_hi;
    int mac_lo;
    int ip;
    int netmask;
    int gateway;
    int dns;
    int tx_cnt;
    int rx_cnt;
    int drop_cnt;
} net_info_t;

typedef struct {
    int valid;
    int ip;
    int mac_hi;
    int mac_lo;
} net_arp_entry_t;

typedef struct {
    int fd;
    int ip;
    int port;
    int buf;
    int len;
    int flags;
} net_req_t;

/* FSCTL opcodes */
#define FSCTL_FSCK_CHECK     0
#define FSCTL_FSCK_REPAIR    1
#define FSCTL_STAT_CACHE     2

/* SHM opcodes */
#define SHM_OP_OPEN          0
#define SHM_OP_ATTACH        1
#define SHM_OP_DETACH        2
#define SHM_OP_UNLINK        3

/* SIGMASK how values */
#define SIG_BLOCK            0
#define SIG_UNBLOCK          1
#define SIG_SETMASK          2

/* PTY opcodes */
#define PTY_OP_OPEN    0
#define PTY_OP_SET_SZ  1
#define PTY_OP_GET_SZ  2
#define PTY_OP_AVAIL   3
#define PTY_OP_EOF     4

/* KSTAT opcodes */
#define KSTAT_CORE_INFO      0
#define KSTAT_MEM_INFO       1
#define KSTAT_PREEMPT_ACTIVE 2
#define KSTAT_IRQ_MASK       3
#define KSTAT_IRQ_UNMASK     4

/* DMA opcodes */
#define DMA_OP_BANK_FILL     0
#define DMA_OP_BANK_COPY     1

/* FPU opcodes */
#define FPU_OP_ITOF          0
#define FPU_OP_FTOI          1
#define FPU_OP_ADD           2
#define FPU_OP_SUB           3
#define FPU_OP_MUL           4
#define FPU_OP_DIV           5

/* THREAD opcodes */
#define THREAD_OP_SPAWN      0
#define THREAD_OP_RUN        1

/* SMP_JOB opcodes */
#define SMP_JOB_SPAWN        0
#define SMP_JOB_WAIT         1

#define SPAWN_FG       0
#define SPAWN_BG       1
#define SPAWN_PREEMPT  2
#define SPAWN_NOWAIT   4
#define SPAWN_CORE0    8 /* keep a preemptive process on Core 0 */
#define SPAWN_SERVICE 16 /* init only: group bits 8..15, priority (0..2) bits 16..17 */
#define WNOHANG        1
#define WUNTRACED      2

#define SEEK_SET       0
#define SEEK_CUR       1
#define SEEK_END       2

typedef struct {
    int type;
    int size;
    int ino;
    int mode;
    int uid;
    int gid;
} mstat_t;

typedef struct {
    int clean;
    int inodes_used;
    int blocks_used;
    int bad_ptrs;
    int dup_blks;
    int orphans;
    int bmp_fixes;
    int sb_bad;
} fsck_info_t;

typedef struct {
    int pid;
    int core;
    int state;
    int rc;
    char name[16];
    int prio;
    int res;
    int ticks;
} procinfo_t;

#endif
