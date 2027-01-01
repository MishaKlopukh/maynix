#include "syscall.h"
#include "../include/maynix/service.h"
#include "io.h"
#include "proc.h"
#include "vmm.h"
#include "res.h"
#include "net.h"
#include "debug.h"
#include "../drivers/dma.h"
#include "../drivers/math_hw.h"
#include "../drivers/fb.h"
#include "../drivers/smp.h"

int g_exec_buf[KEXEC_BUF_WORDS];
static int g_gfx_x;
static int g_gfx_y;
static int g_gfx_bg;

#define MAX_FDS    32
#define FD_NONE    0
#define FD_CONSOLE 1
#define FD_FILE    2
#define FD_NULL    3
#define FD_PIPE_R  4
#define FD_PIPE_W  5
#define FD_TTY     6
#define FD_PTY_M   7
#define FD_PTY_S   8
#define FD_SOCK    9
#define FD_FLAG_CLOEXEC 0x1000

/* Clean SHRAM partitioning above PCBs (0x10000..0x17FFF) and below stacks (0x20000+):
 *   0x18000..0x1BFFF : 8 kernel pipe blocks (2048w each: [0..5]=meta, [8..2047]=data)
 *   0x1C000..0x1CFFF : 8 spawn/argv staging slots (512w each = 4Kw)
 *   0x1D000..0x1D7FF : 8 preemptive PTASK argv arenas (256w each = 2Kw)
 *   0x1D800..0x1DBFF : 8 SMP task context slots (128w each = 1Kw)
 *   0x1DC00..0x1DE7F : exit records and next synthetic PID
 *   0x1DE80..0x1DFFF : shared MEX2/stage/bank_owner/C0REQ tables (384w)
 *   0x1E000..0x1EFFF : 4 PTY blocks (1024w each: [0..10]=meta, [16..143]=in, [144..1023]=out)
 *   0x1F000..0x1FFFF : userspace Window Manager shared state (4Kw) */
#define MAX_PIPES       8
#define KPIPE_STRIDE    2048
#define KPIPE_HDR       8
#define KPIPE_CAP       2040
#define KPIPE_SH_OFF    0x18000
#define STAGE_SH_OFF    0x1C000
#define STAGE_DEPTHS    8
#define STAGE_WORDS     512
#define STAGE_ARGV_MAX  32
#define STAGE_POOL_MAX  (STAGE_WORDS - STAGE_ARGV_MAX)

#define MAX_PTYS        4
#define KPTY_SH_OFF     0x1E000
#define KPTY_STRIDE     1024
#define PTY_IN_OFF      16
#define PTY_IN_CAP      128
#define PTY_OUT_OFF     144
#define PTY_OUT_CAP     880
#define PTY_LRAM_IN     64
#define PTY_LRAM_OUT    128

/* Shared SHRAM kernel tables (valid when g_hw.shram_words >= 0x140000) */
#define MEX2_PID_SH     (SHRAM_BASE + 0x1DE80) /* 16w */
#define MEX2_OWNER_SH   (SHRAM_BASE + 0x1DE90) /* 16w */
#define MEX2_NAME_SH    (SHRAM_BASE + 0x1DEA0) /* 256w */
#define STAGE_USED_SH   (SHRAM_BASE + 0x1DFA0) /* 8w */
#define STAGE_OWN_SH    (SHRAM_BASE + 0x1DFA8) /* 8w */

#define SMP_M10_PREEMPT (1 << 24)
#define SMP_M10_NOWAIT  (1 << 25)

/* Wait channels */
#define WCHAN_WAIT       0x100
#define WCHAN_PIPE_R(p)  (0x200 + (p))
#define WCHAN_PIPE_W(p)  (0x300 + (p))
#define WCHAN_PTY_IN(p)  (0x400 + (p))
#define WCHAN_PTY_OUT(p) (0x500 + (p))

/* Kernel signal constants (mirroring include/libc/signal.h) */
#define KSIG_KILL        9
#define KSIG_PIPE        13
#define KSIG_TERM        15
#define KSIG_CHLD        17
#define KSIG_CONT        18
#define KSIG_STOP        19
#define KSIG_NSIG        24
#define KSIG_DFL         0
#define KSIG_IGN         1

/* Kernel shared-memory segments */
#define MAX_SHM          8

#define PREEMPT_MAX_TASKS 8
#define MAX_FD_TASKS      (PREEMPT_MAX_TASKS + 1)
#define PTASK_SH_OFF      0x0200
#define PTASK_WORDS       64
#define PTASK_ARGV_MAX    4
#define PTASK_POOL_MAX    (PTASK_WORDS - PTASK_ARGV_MAX)
#define PTASK_BIG_SH_OFF  0x1D000
#define PTASK_BIG_WORDS   256
#define PTASK_BIG_ARGV    16
#define PTASK_BIG_POOL    (PTASK_BIG_WORDS - PTASK_BIG_ARGV)

static int ptask_words(void)    { return (g_hw.shram_words >= 0x140000) ? PTASK_BIG_WORDS : PTASK_WORDS; }
static int ptask_argv_max(void) { return (g_hw.shram_words >= 0x140000) ? PTASK_BIG_ARGV : PTASK_ARGV_MAX; }
static int ptask_pool_max(void) { return (g_hw.shram_words >= 0x140000) ? PTASK_BIG_POOL : PTASK_POOL_MAX; }
static int ptask_base(int ts) {
    int off = (g_hw.shram_words >= 0x140000) ? PTASK_BIG_SH_OFF : PTASK_SH_OFF;
    return SHRAM_BASE + off + ts * ptask_words();
}

static int g_ptask_pid[PREEMPT_MAX_TASKS];
static int g_ptask_slot[PREEMPT_MAX_TASKS];
static int g_ptask_entry[PREEMPT_MAX_TASKS];
static int g_ptask_argc[PREEMPT_MAX_TASKS];

static int g_stage_used[STAGE_DEPTHS];
static int g_stage_owner[STAGE_DEPTHS];
static int g_mex2_owner[MEX2_MAX_SLOTS];

static int g_fd_type[MAX_FD_TASKS * MAX_FDS];
static int g_fd_ino[MAX_FD_TASKS * MAX_FDS];
static int g_fd_pos[MAX_FD_TASKS * MAX_FDS];
static int g_fd_flags[MAX_FD_TASKS * MAX_FDS];
static int g_fd_pipe[MAX_FD_TASKS * MAX_FDS];
static int g_task_cwd[MAX_FD_TASKS];
static int g_task_uid[MAX_FD_TASKS];
static int g_task_gid[MAX_FD_TASKS];
static int g_task_service[MAX_FD_TASKS];
static int g_task_argc[MAX_FD_TASKS];
static char **g_task_argv[MAX_FD_TASKS];

/* Pipe circular ring buffers in SHRAM (0x18000..0x1BFFF when >=1.25Mw, else LRAM fallback) */
static char g_pipe_lram[2 * 128];
static int  g_pipe_head[MAX_PIPES];
static int  g_pipe_tail[MAX_PIPES];
static int  g_pipe_cnt[MAX_PIPES];
static int  g_pipe_readers[MAX_PIPES];
static int  g_pipe_writers[MAX_PIPES];
static int  g_pipe_fifo_ino[MAX_PIPES];
static int  g_pipe_next;

/* Signal handlers per task slot */
static int  g_sig_handlers[MAX_FD_TASKS * KSIG_NSIG];
static int  g_in_sig_deliver[MAX_FD_TASKS];

/* Shared memory segments backed by VMM_OWNER_SHM banks */
static int  g_shm_key[MAX_SHM];
static int  g_shm_bank[MAX_SHM];
static int  g_shm_unlink[MAX_SHM];
static int  g_shm_refs[MAX_SHM];
static int  g_shm_task_ref[MAX_FD_TASKS * MAX_SHM];

/* PTY ring buffers in SHRAM (0x1E000..0x1EFFF when >=1.25Mw, else LRAM fallback) */
static char g_pty_lram[PTY_LRAM_IN + PTY_LRAM_OUT];
static int  g_pty_in_head[MAX_PTYS];
static int  g_pty_in_tail[MAX_PTYS];
static int  g_pty_in_cnt[MAX_PTYS];
static int  g_pty_out_head[MAX_PTYS];
static int  g_pty_out_tail[MAX_PTYS];
static int  g_pty_out_cnt[MAX_PTYS];
static int  g_pty_mrefs[MAX_PTYS];
static int  g_pty_srefs[MAX_PTYS];
static int  g_pty_raw[MAX_PTYS];
static int  g_pty_cols[MAX_PTYS];
static int  g_pty_rows[MAX_PTYS];
static int  g_pty_eof[MAX_PTYS];

/* Keep all 235 records below MEX2_PID_SH. PID zero denotes a free entry.
 * Status words fit between the last cache block and the SRAM lock. */
#define REAP_MAX 235
#define REAP_NEXT_PID (SMP_REAP_BASE + REAP_MAX * 2)
#define REAP_PID_ADDR(i)    (SMP_REAP_BASE + (i) * 2)
#define REAP_PARENT_ADDR(i) (REAP_PID_ADDR(i) + 1)
#define REAP_STATUS_ADDR(i) (SHRAM_BASE + 0xFF00 + (i))
#define REAP_PID(i)    peek(REAP_PID_ADDR(i))
#define REAP_STATUS(i) peek(REAP_STATUS_ADDR(i))
#define REAP_PARENT(i) peek(REAP_PARENT_ADDR(i))
#define REAP_VALID(i)  (REAP_PID(i) != 0)

static int kirq_save(void) {
    int en = peek(MMIO_INT_ENABLE);
    if (en) poke(MMIO_INT_ENABLE, 0);
    return en;
}

static void kirq_restore(int en) {
    if (en && (g_preempt_active || g_debug_active)) poke(MMIO_INT_ENABLE, 1);
}

static int reap_next_synthetic_pid(void) {
    int irq = kirq_save();
    klock_acquire(KLOCK_SYS);
    int pid = peek(REAP_NEXT_PID);
    if (pid < 0x40000000) pid = 0x40000000;
    poke(REAP_NEXT_PID, pid + 1);
    klock_release(KLOCK_SYS);
    kirq_restore(irq);
    return pid;
}


static int pid_to_task_slot(int pid) {
    if (pid <= 0) return 0;
    int i;
    for (i = 0; i < PREEMPT_MAX_TASKS; i++) {
        if (g_ptask_pid[i] == pid) return i + 1;
    }
    int shared = proc_thread_slot(pid);
    return shared >= 0 ? shared : 0;
}

static int cur_task_slot(void) {
    return pid_to_task_slot(g_cur_pid);
}

static int fd_idx(int ts, int fd) {
    return ts * MAX_FDS + fd;
}

static int cur_cwd(void) {
    int ts = cur_task_slot();
    if (ts == 0) return g_cwd;
    return g_task_cwd[ts];
}

static void set_cur_cwd(int ino) {
    int ts = cur_task_slot();
    g_task_cwd[ts] = ino;
    if (ts == 0) g_cwd = ino;
}

static int pipe_meta_addr(int p, int f) {
    return SHRAM_BASE + KPIPE_SH_OFF + (p % MAX_PIPES) * KPIPE_STRIDE + f;
}
static int pipe_m_get(int p, int f) {
    if (g_hw.shram_words >= 0x140000) return peek(pipe_meta_addr(p, f));
    if (f == 0) return g_pipe_head[p];
    if (f == 1) return g_pipe_tail[p];
    if (f == 2) return g_pipe_cnt[p];
    if (f == 3) return g_pipe_readers[p];
    if (f == 4) return g_pipe_writers[p];
    return g_pipe_fifo_ino[p];
}
static void pipe_m_set(int p, int f, int v) {
    if (g_hw.shram_words >= 0x140000) { poke(pipe_meta_addr(p, f), v); return; }
    if (f == 0) g_pipe_head[p] = v;
    else if (f == 1) g_pipe_tail[p] = v;
    else if (f == 2) g_pipe_cnt[p] = v;
    else if (f == 3) g_pipe_readers[p] = v;
    else if (f == 4) g_pipe_writers[p] = v;
    else g_pipe_fifo_ino[p] = v;
}

static int pty_meta_addr(int p, int f) {
    return SHRAM_BASE + KPTY_SH_OFF + (p % MAX_PTYS) * KPTY_STRIDE + f;
}
static int pty_m_get(int p, int f) {
    if (g_hw.shram_words >= 0x140000) return peek(pty_meta_addr(p, f));
    if (f == 0) return g_pty_in_head[p];
    if (f == 1) return g_pty_in_tail[p];
    if (f == 2) return g_pty_in_cnt[p];
    if (f == 3) return g_pty_out_head[p];
    if (f == 4) return g_pty_out_tail[p];
    if (f == 5) return g_pty_out_cnt[p];
    if (f == 6) return g_pty_mrefs[p];
    if (f == 7) return g_pty_srefs[p];
    if (f == 8) return g_pty_raw[p];
    if (f == 9) return g_pty_cols[p];
    if (f == 10) return g_pty_rows[p];
    return g_pty_eof[p];
}
static void pty_m_set(int p, int f, int v) {
    if (g_hw.shram_words >= 0x140000) { poke(pty_meta_addr(p, f), v); return; }
    if (f == 0) g_pty_in_head[p] = v;
    else if (f == 1) g_pty_in_tail[p] = v;
    else if (f == 2) g_pty_in_cnt[p] = v;
    else if (f == 3) g_pty_out_head[p] = v;
    else if (f == 4) g_pty_out_tail[p] = v;
    else if (f == 5) g_pty_out_cnt[p] = v;
    else if (f == 6) g_pty_mrefs[p] = v;
    else if (f == 7) g_pty_srefs[p] = v;
    else if (f == 8) g_pty_raw[p] = v;
    else if (f == 9) g_pty_cols[p] = v;
    else if (f == 10) g_pty_rows[p] = v;
    else g_pty_eof[p] = v;
}

static int mex2_pid_get(int s)   { return (g_hw.shram_words >= 0x140000) ? peek(MEX2_PID_SH + s) : g_mex2_pid[s]; }
static void mex2_pid_set(int s, int v) { if (g_hw.shram_words >= 0x140000) poke(MEX2_PID_SH + s, v); g_mex2_pid[s] = v; }
static int mex2_own_get(int s)   { return (g_hw.shram_words >= 0x140000) ? peek(MEX2_OWNER_SH + s) : g_mex2_owner[s]; }
static void mex2_own_set(int s, int v) { if (g_hw.shram_words >= 0x140000) poke(MEX2_OWNER_SH + s, v); g_mex2_owner[s] = v; }
static char *mex2_name_ptr(int s) { return (g_hw.shram_words >= 0x140000) ? ((char *)MEX2_NAME_SH + s * 16) : &g_mex2_name[s * 16]; }
static int stage_used_get(int d) { return (g_hw.shram_words >= 0x140000) ? peek(STAGE_USED_SH + d) : g_stage_used[d]; }
static void stage_used_set(int d, int v) { if (g_hw.shram_words >= 0x140000) poke(STAGE_USED_SH + d, v); g_stage_used[d] = v; }
static int stage_own_get(int d)  { return (g_hw.shram_words >= 0x140000) ? peek(STAGE_OWN_SH + d) : g_stage_owner[d]; }
static void stage_own_set(int d, int v) { if (g_hw.shram_words >= 0x140000) poke(STAGE_OWN_SH + d, v); g_stage_owner[d] = v; }

static int wc_to_bit(int wc) {
    if (wc == WCHAN_WAIT) return 1;
    if (wc >= 0x400 && wc < 0x404) return 1 << (1 + (wc - 0x400));
    if (wc >= 0x500 && wc < 0x504) return 1 << (5 + (wc - 0x500));
    if (wc >= 0x200 && wc < 0x208) return 1 << (9 + (wc - 0x200));
    if (wc >= 0x300 && wc < 0x308) return 1 << (17 + (wc - 0x300));
    return 0;
}

static void wake_chan_any(int wc) {
    if (hw_core_id() == 0) proc_wake_chan(wc);
    else smp_wake_signal(wc_to_bit(wc));
}

static char *pipe_buf_ptr(int pid) {
    if (g_hw.shram_words >= 0x140000) {
        return (char *)(SHRAM_BASE + KPIPE_SH_OFF + (pid % MAX_PIPES) * KPIPE_STRIDE + KPIPE_HDR);
    }
    return &g_pipe_lram[(pid & 1) * 128];
}

static int pipe_cap(void) {
    return (g_hw.shram_words >= 0x140000) ? KPIPE_CAP : 128;
}

static char *pty_in_buf(int p) {
    if (g_hw.shram_words >= 0x140000) {
        return (char *)(SHRAM_BASE + KPTY_SH_OFF + (p % MAX_PTYS) * KPTY_STRIDE + PTY_IN_OFF);
    }
    return &g_pty_lram[0];
}

static char *pty_out_buf(int p) {
    if (g_hw.shram_words >= 0x140000) {
        return (char *)(SHRAM_BASE + KPTY_SH_OFF + (p % MAX_PTYS) * KPTY_STRIDE + PTY_OUT_OFF);
    }
    return &g_pty_lram[PTY_LRAM_IN];
}

static int pty_in_cap(void) {
    return (g_hw.shram_words >= 0x140000) ? PTY_IN_CAP : PTY_LRAM_IN;
}

static int pty_out_cap(void) {
    return (g_hw.shram_words >= 0x140000) ? PTY_OUT_CAP : PTY_LRAM_OUT;
}

static int pipe_other_task_has(int p, int ftype, int my_ts) {
    if (g_preempt_active && g_cur_pid > 0 && proc_count_sharing(g_cur_pid) > 1) return 1;
    int ts2, fd;
    for (ts2 = 0; ts2 < MAX_FD_TASKS; ts2++) {
        if (ts2 == my_ts) continue;
        for (fd = 0; fd < MAX_FDS; fd++) {
            int idx = fd_idx(ts2, fd);
            if (g_fd_type[idx] == ftype && g_fd_pipe[idx] == p) return 1;
        }
    }
    return 0;
}

static void fd_ref_inc(int idx) {
    int t = g_fd_type[idx];
    int p = g_fd_pipe[idx];
    if (t == FD_PIPE_R) pipe_m_set(p, 3, pipe_m_get(p, 3) + 1);
    else if (t == FD_PIPE_W) pipe_m_set(p, 4, pipe_m_get(p, 4) + 1);
    else if (t == FD_PTY_M) pty_m_set(p, 6, pty_m_get(p, 6) + 1);
    else if (t == FD_PTY_S) pty_m_set(p, 7, pty_m_get(p, 7) + 1);
}

static void fd_ref_dec(int idx) {
    int t = g_fd_type[idx];
    int p = g_fd_pipe[idx];
    if (t == FD_PIPE_R) {
        int r = pipe_m_get(p, 3);
        if (r > 0) pipe_m_set(p, 3, r - 1);
        wake_chan_any(WCHAN_PIPE_W(p));
        if (pipe_m_get(p, 3) == 0 && pipe_m_get(p, 4) == 0) {
            pipe_m_set(p, 5, 0);
            pipe_m_set(p, 0, 0); pipe_m_set(p, 1, 0); pipe_m_set(p, 2, 0);
        }
    } else if (t == FD_PIPE_W) {
        int w = pipe_m_get(p, 4);
        if (w > 0) pipe_m_set(p, 4, w - 1);
        wake_chan_any(WCHAN_PIPE_R(p));
        if (pipe_m_get(p, 3) == 0 && pipe_m_get(p, 4) == 0) {
            pipe_m_set(p, 5, 0);
            pipe_m_set(p, 0, 0); pipe_m_set(p, 1, 0); pipe_m_set(p, 2, 0);
        }
    } else if (t == FD_PTY_M) {
        int m = pty_m_get(p, 6);
        if (m > 0) pty_m_set(p, 6, m - 1);
        wake_chan_any(WCHAN_PTY_IN(p));
        wake_chan_any(WCHAN_PTY_OUT(p));
    } else if (t == FD_PTY_S) {
        int s = pty_m_get(p, 7);
        if (s > 0) pty_m_set(p, 7, s - 1);
        wake_chan_any(WCHAN_PTY_IN(p));
        wake_chan_any(WCHAN_PTY_OUT(p));
    } else if (t == FD_SOCK) {
        net_sock_close(p);
    }
}

static int fd_alloc_task(int ts, int min_fd) {
    int fd;
    for (fd = min_fd; fd < MAX_FDS; fd++) {
        if (g_fd_type[fd_idx(ts, fd)] == FD_NONE) return fd;
    }
    return -1;
}

static int ksys_close_task(int ts, int fd) {
    if (fd < 0 || fd >= MAX_FDS) return -1;
    int idx = fd_idx(ts, fd);
    if (g_fd_type[idx] == FD_NONE) return -1;
    fd_ref_dec(idx);
    g_fd_type[idx] = FD_NONE;
    g_fd_ino[idx] = 0;
    g_fd_pos[idx] = 0;
    g_fd_flags[idx] = 0;
    g_fd_pipe[idx] = 0;
    return 0;
}

static int ksys_close(int fd) {
    return ksys_close_task(cur_task_slot(), fd);
}

static int ksys_dup(int oldfd) {
    int ts = cur_task_slot();
    if (oldfd < 0 || oldfd >= MAX_FDS) return -1;
    int oidx = fd_idx(ts, oldfd);
    if (g_fd_type[oidx] == FD_NONE) return -1;
    int nfd = fd_alloc_task(ts, 0);
    if (nfd < 0) return -1;
    int nidx = fd_idx(ts, nfd);
    g_fd_type[nidx]  = g_fd_type[oidx];
    g_fd_ino[nidx]   = g_fd_ino[oidx];
    g_fd_pos[nidx]   = g_fd_pos[oidx];
    g_fd_flags[nidx] = g_fd_flags[oidx] & ~FD_FLAG_CLOEXEC;
    g_fd_pipe[nidx]  = g_fd_pipe[oidx];
    fd_ref_inc(nidx);
    return nfd;
}

static int ksys_dup2(int oldfd, int newfd) {
    int ts = cur_task_slot();
    if (oldfd < 0 || oldfd >= MAX_FDS || newfd < 0 || newfd >= MAX_FDS) return -1;
    int oidx = fd_idx(ts, oldfd);
    if (g_fd_type[oidx] == FD_NONE) return -1;
    if (oldfd == newfd) return newfd;
    int nidx = fd_idx(ts, newfd);
    if (g_fd_type[nidx] != FD_NONE) ksys_close_task(ts, newfd);
    g_fd_type[nidx]  = g_fd_type[oidx];
    g_fd_ino[nidx]   = g_fd_ino[oidx];
    g_fd_pos[nidx]   = g_fd_pos[oidx];
    g_fd_flags[nidx] = g_fd_flags[oidx] & ~FD_FLAG_CLOEXEC;
    g_fd_pipe[nidx]  = g_fd_pipe[oidx];
    fd_ref_inc(nidx);
    return newfd;
}

static int ksys_pipe(int *fds) {
    if (!fds) return -1;
    int ts = cur_task_slot();
    int rfd = fd_alloc_task(ts, 3);
    if (rfd < 0) return -1;
    int ridx = fd_idx(ts, rfd);
    g_fd_type[ridx] = FD_PIPE_R;
    int wfd = fd_alloc_task(ts, 3);
    if (wfd < 0) { g_fd_type[ridx] = FD_NONE; return -1; }
    int widx = fd_idx(ts, wfd);
    int pid = -1, k;
    for (k = 0; k < MAX_PIPES; k++) {
        int cand = (g_pipe_next + k) % MAX_PIPES;
        if (pipe_m_get(cand, 3) == 0 && pipe_m_get(cand, 4) == 0 && pipe_m_get(cand, 5) == 0) {
            pid = cand;
            break;
        }
    }
    if (pid < 0) {
        g_fd_type[ridx] = FD_NONE;
        return -23; /* -ENFILE */
    }
    g_pipe_next = (pid + 1) % MAX_PIPES;
    pipe_m_set(pid, 0, 0);
    pipe_m_set(pid, 1, 0);
    pipe_m_set(pid, 2, 0);
    pipe_m_set(pid, 5, 0);
    pipe_m_set(pid, 3, 1);
    pipe_m_set(pid, 4, 1);
    g_fd_type[ridx] = FD_PIPE_R; g_fd_pipe[ridx] = pid; g_fd_ino[ridx] = 0; g_fd_pos[ridx] = 0; g_fd_flags[ridx] = 0;
    g_fd_type[widx] = FD_PIPE_W; g_fd_pipe[widx] = pid; g_fd_ino[widx] = 0; g_fd_pos[widx] = 0; g_fd_flags[widx] = 0;
    fds[0] = rfd;
    fds[1] = wfd;
    return 0;
}

static int ksys_pty(int op, int a1, int a2) {
    int ts = cur_task_slot();
    if (op == PTY_OP_OPEN) {
        int *fds = (int *)a1;
        if (!fds) return -1;
        int maxp = (g_hw.shram_words >= 0x140000) ? MAX_PTYS : 1;
        int p = -1, k;
        for (k = 0; k < maxp; k++) {
            if (pty_m_get(k, 6) == 0 && pty_m_get(k, 7) == 0) { p = k; break; }
        }
        if (p < 0) return -1;
        int mfd = fd_alloc_task(ts, 3);
        if (mfd < 0) return -1;
        int midx = fd_idx(ts, mfd);
        g_fd_type[midx] = FD_PTY_M;
        int sfd = fd_alloc_task(ts, 3);
        if (sfd < 0) { g_fd_type[midx] = FD_NONE; return -1; }
        int sidx = fd_idx(ts, sfd);
        pty_m_set(p, 0, 0); pty_m_set(p, 1, 0); pty_m_set(p, 2, 0);
        pty_m_set(p, 3, 0); pty_m_set(p, 4, 0); pty_m_set(p, 5, 0);
        pty_m_set(p, 6, 1); pty_m_set(p, 7, 1);
        pty_m_set(p, 8, 0); pty_m_set(p, 9, 80); pty_m_set(p, 10, 24);
        pty_m_set(p, 11, 0);
        g_fd_type[midx] = FD_PTY_M; g_fd_pipe[midx] = p; g_fd_ino[midx] = 0; g_fd_pos[midx] = 0; g_fd_flags[midx] = FD_FLAG_CLOEXEC;
        g_fd_type[sidx] = FD_PTY_S; g_fd_pipe[sidx] = p; g_fd_ino[sidx] = 0; g_fd_pos[sidx] = 0; g_fd_flags[sidx] = 0;
        fds[0] = mfd;
        fds[1] = sfd;
        return 0;
    }
    int fd = a1;
    if (fd < 0 || fd >= MAX_FDS) return -1;
    int idx = fd_idx(ts, fd);
    int t = g_fd_type[idx];
    if (t != FD_PTY_M && t != FD_PTY_S) return -1;
    int p = g_fd_pipe[idx];
    if (op == PTY_OP_EOF) {
        if (t != FD_PTY_M) return -1;
        pty_m_set(p, 11, 1);
        wake_chan_any(WCHAN_PTY_IN(p));
        return 0;
    }
    if (op == PTY_OP_SET_SZ) {
        int c = a2 & 0xFFFF;
        int r = (a2 >> 16) & 0xFFFF;
        if (c < 1) c = 1;
        if (r < 1) r = 1;
        pty_m_set(p, 9, c);
        pty_m_set(p, 10, r);
        return 0;
    }
    if (op == PTY_OP_GET_SZ) {
        return ((pty_m_get(p, 10) & 0xFFFF) << 16) | (pty_m_get(p, 9) & 0xFFFF);
    }
    if (op == PTY_OP_AVAIL) {
        if (t == FD_PTY_M) {
            int oc = pty_m_get(p, 5);
            if (oc > 0) return oc;
            if (pty_m_get(p, 7) == 0) return -1;
            return 0;
        } else {
            int ic = pty_m_get(p, 2);
            if (ic > 0) return ic;
            if (pty_m_get(p, 6) == 0 || pty_m_get(p, 11)) return -1;
            return 0;
        }
    }
    return -1;
}

void ksys_reset_stdio(void) {
    int i0 = fd_idx(0, STDIN_FILENO);
    int i1 = fd_idx(0, STDOUT_FILENO);
    int i2 = fd_idx(0, STDERR_FILENO);
    g_fd_type[i0] = FD_CONSOLE; g_fd_ino[i0] = 0; g_fd_pos[i0] = 0; g_fd_flags[i0] = 0; g_fd_pipe[i0] = 0;
    g_fd_type[i1] = FD_CONSOLE; g_fd_ino[i1] = 0; g_fd_pos[i1] = 0; g_fd_flags[i1] = 0; g_fd_pipe[i1] = 0;
    g_fd_type[i2] = FD_CONSOLE; g_fd_ino[i2] = 0; g_fd_pos[i2] = 0; g_fd_flags[i2] = 0; g_fd_pipe[i2] = 0;
}

static int ksys_open(const char *path, int flags) {
    if (!path) return -1;
    if ((flags & O_BYTES) && (flags & O_WORDS)) return -1;
    int ts = cur_task_slot();
    if (strcmp(path, "/dev/stdin") == 0)  return ksys_dup(STDIN_FILENO);
    if (strcmp(path, "/dev/stdout") == 0) return ksys_dup(STDOUT_FILENO);
    if (strcmp(path, "/dev/stderr") == 0) return ksys_dup(STDERR_FILENO);
    if (strcmp(path, "/dev/null") == 0) {
        int fd = fd_alloc_task(ts, 3);
        if (fd < 0) return -1;
        int idx = fd_idx(ts, fd);
        g_fd_type[idx] = FD_NULL; g_fd_ino[idx] = 0; g_fd_pos[idx] = 0; g_fd_flags[idx] = flags; g_fd_pipe[idx] = 0;
        return fd;
    }
    if (strcmp(path, "/dev/console") == 0) {
        int fd = fd_alloc_task(ts, 3);
        if (fd < 0) return -1;
        int idx = fd_idx(ts, fd);
        g_fd_type[idx] = FD_CONSOLE; g_fd_ino[idx] = 0; g_fd_pos[idx] = 0; g_fd_flags[idx] = flags; g_fd_pipe[idx] = 0;
        return fd;
    }
    if (strcmp(path, "/dev/tty") == 0) {
        if (g_fd_type[fd_idx(ts, STDIN_FILENO)] == FD_PTY_S) return ksys_dup(STDIN_FILENO);
        int fd = fd_alloc_task(ts, 3);
        if (fd < 0) return -1;
        int idx = fd_idx(ts, fd);
        g_fd_type[idx] = FD_TTY; g_fd_ino[idx] = 0; g_fd_pos[idx] = 0; g_fd_flags[idx] = flags; g_fd_pipe[idx] = 0;
        return fd;
    }

    int cwd = cur_cwd();
    klock_acquire(KLOCK_MFS);
    int ino = mfs_resolve(cwd, path);
    if (ino == -40) { klock_release(KLOCK_MFS); return -40; } /* -ELOOP */
    if (ino < 0 && (flags & O_CREAT)) {
        ino = mfs_create(cwd, path, FT_FILE);
    }
    if (ino < 0 || g_inodes[ino].type == FT_DIR) { klock_release(KLOCK_MFS); return -1; }
    int want = 4;
    if (flags & O_WRONLY) want = 2;
    else if (flags & O_RDWR) want = 6;
    if (mfs_check_perm(ino, g_task_uid[ts], g_task_gid[ts], want) < 0) {
        klock_release(KLOCK_MFS);
        return -13; /* -EACCES */
    }
    int itype = g_inodes[ino].type;
    if (itype == FT_FIFO) {
        klock_release(KLOCK_MFS);
        klock_acquire(KLOCK_SYS);
        int p = -1, k;
        for (k = 0; k < MAX_PIPES; k++) {
            if (pipe_m_get(k, 5) == ino) { p = k; break; }
        }
        if (p < 0) {
            for (k = 0; k < MAX_PIPES; k++) {
                if (pipe_m_get(k, 3) == 0 && pipe_m_get(k, 4) == 0 && pipe_m_get(k, 5) == 0) {
                    p = k; break;
                }
            }
            if (p < 0) { klock_release(KLOCK_SYS); return -23; } /* -ENFILE */
            pipe_m_set(p, 0, 0);
            pipe_m_set(p, 1, 0);
            pipe_m_set(p, 2, 0);
            pipe_m_set(p, 3, 0);
            pipe_m_set(p, 4, 0);
            pipe_m_set(p, 5, ino);
        }
        int fd = fd_alloc_task(ts, 3);
        if (fd < 0) { klock_release(KLOCK_SYS); return -1; }
        int idx = fd_idx(ts, fd);
        int is_wr = (flags & O_WRONLY) || (flags & O_RDWR);
        g_fd_type[idx]  = is_wr ? FD_PIPE_W : FD_PIPE_R;
        g_fd_ino[idx]   = ino;
        g_fd_pos[idx]   = 0;
        g_fd_flags[idx] = flags;
        g_fd_pipe[idx]  = p;
        fd_ref_inc(idx);
        wake_chan_any(is_wr ? WCHAN_PIPE_R(p) : WCHAN_PIPE_W(p));
        klock_release(KLOCK_SYS);
        while (g_preempt_active && g_cur_pid > 0 && proc_count_sharing(g_cur_pid) > 1) {
            if (is_wr ? (pipe_m_get(p, 3) > 0) : (pipe_m_get(p, 4) > 0)) break;
            if (proc_get_sig_pend(g_cur_pid) & ~proc_get_sig_mask(g_cur_pid)) break;
            proc_block_on(is_wr ? WCHAN_PIPE_W(p) : WCHAN_PIPE_R(p));
            poke(MMIO_INT_ENABLE, 1);
            poke(MMIO_INT_ENABLE, 0);
        }
        return fd;
    }
    if ((flags & O_TRUNC) && itype == FT_FILE) {
        mfs_truncate(ino);
    }
    int isz = g_inodes[ino].size;
    klock_release(KLOCK_MFS);
    int fd = fd_alloc_task(ts, 3);
    if (fd < 0) return -1;
    int idx = fd_idx(ts, fd);
    g_fd_type[idx]  = FD_FILE;
    g_fd_ino[idx]   = ino;
    g_fd_pos[idx]   = (flags & O_APPEND) ? isz : 0;
    g_fd_flags[idx] = flags;
    g_fd_pipe[idx]  = 0;
    return fd;
}

static void smp_poll_c0_spawn_req(void);
static void maybe_stop_preempt(void);

int ksys_read_fd(int fd, char *buf, int len) {
    if (fd < 0 || fd >= MAX_FDS || len <= 0) return -1;
    int ts = cur_task_slot();
    int idx = fd_idx(ts, fd);
    int t = g_fd_type[idx];
    if (t == FD_NONE) return -1;
    if (t == FD_NULL || t == FD_TTY) return 0;
    if (t == FD_CONSOLE) {
        int i;
        int poll_c0 = (hw_core_id() == 0 && g_hw.n_cores > 1 && g_hw.shram_words >= 0x140000 &&
                       ((peek(0x32) & 2) != 0 || g_preempt_active || peek(C0REQ_BASE + 0) == 1));
        if (poll_c0) poke(C0REQ_BASE + 5, 1);
        for (i = 0; i < len; i++) {
            if (poll_c0) {
                while ((peek(0x32) & 1) == 0) {
                    smp_poll_c0_spawn_req();
                    if (g_preempt_active) {
                        if (proc_count_active() == 0) maybe_stop_preempt();
                        else proc_yield();
                    } else {
                        int w;
                        for (w = 0; w < 32; w++) {}
                    }
                }
            }
            int c = getc();
            if (c < 0) break;
            buf[i] = c;
        }
        if (poll_c0) poke(C0REQ_BASE + 5, 0);
        return i;
    }
    if (t == FD_PTY_M) {
        int irq = kirq_save();
        klock_acquire(KLOCK_SYS);
        int p = g_fd_pipe[idx];
        char *ob = pty_out_buf(p);
        int cap = pty_out_cap();
        int got = 0;
        int oh = pty_m_get(p, 3);
        int oc = pty_m_get(p, 5);
        while (got < len && oc > 0) {
            buf[got++] = ob[oh];
            oh = (oh + 1) % cap;
            oc--;
        }
        pty_m_set(p, 3, oh);
        pty_m_set(p, 5, oc);
        if (got > 0) wake_chan_any(WCHAN_PTY_OUT(p));
        klock_release(KLOCK_SYS);
        kirq_restore(irq);
        return got;
    }
    if (t == FD_SOCK) {
        return net_sock_read(g_fd_pipe[idx], buf, len);
    }
    if (t == FD_PTY_S) {
        int p = g_fd_pipe[idx];
        int on_ap = (hw_core_id() != 0);
        for (;;) {
            int irq = kirq_save();
            klock_acquire(KLOCK_SYS);
            int ic = pty_m_get(p, 2);
            if (ic > 0) {
                char *ib = pty_in_buf(p);
                int cap = pty_in_cap();
                int ih = pty_m_get(p, 0);
                int got = 0;
                while (got < len && ic > 0) {
                    buf[got++] = ib[ih];
                    ih = (ih + 1) % cap;
                    ic--;
                }
                pty_m_set(p, 0, ih);
                pty_m_set(p, 2, ic);
                klock_release(KLOCK_SYS);
                kirq_restore(irq);
                return got;
            }
            int mrefs = pty_m_get(p, 6);
            int eof = pty_m_get(p, 11);
            klock_release(KLOCK_SYS);
            if (eof || mrefs <= 0 || (!g_preempt_active && !on_ap)) {
                kirq_restore(irq);
                return 0;
            }
            if (on_ap) {
                kirq_restore(irq);
                int ksig = smp_check_killed();
                if (ksig) return -4;
                int w;
                for (w = 0; w < 64; w++) {}
                continue;
            }
            if (proc_get_sig_pend(g_cur_pid) & ~proc_get_sig_mask(g_cur_pid)) {
                kirq_restore(irq);
                return -4; /* -EINTR */
            }
            kirq_restore(irq);
            proc_block_on(WCHAN_PTY_IN(p));
        }
    }
    if (t == FD_PIPE_R) {
        int pid = g_fd_pipe[idx];
        int cap = pipe_cap();
        int on_ap = (hw_core_id() != 0);
        for (;;) {
            int irq = kirq_save();
            klock_acquire(KLOCK_SYS);
            int pc = pipe_m_get(pid, 2);
            if (pc > 0) {
                char *pbuf = pipe_buf_ptr(pid);
                int ph = pipe_m_get(pid, 0);
                int got = 0;
                while (got < len && pc > 0) {
                    buf[got++] = pbuf[ph];
                    ph = (ph + 1) % cap;
                    pc--;
                }
                pipe_m_set(pid, 0, ph);
                pipe_m_set(pid, 2, pc);
                wake_chan_any(WCHAN_PIPE_W(pid));
                klock_release(KLOCK_SYS);
                kirq_restore(irq);
                return got;
            }
            int wr = pipe_m_get(pid, 4);
            klock_release(KLOCK_SYS);
            if (wr <= 0 || (!on_ap && (!g_preempt_active || !pipe_other_task_has(pid, FD_PIPE_W, ts)))) {
                kirq_restore(irq);
                return 0;
            }
            if (on_ap) {
                kirq_restore(irq);
                if (smp_check_killed()) return -4;
                int w;
                for (w = 0; w < 64; w++) {}
                continue;
            }
            if (proc_get_sig_pend(g_cur_pid) & ~proc_get_sig_mask(g_cur_pid)) {
                kirq_restore(irq);
                return -4; /* -EINTR */
            }
            proc_block_on(WCHAN_PIPE_R(pid));
            kirq_restore(irq);
        }
    }
    if (t == FD_FILE) {
        int irq = kirq_save();
        klock_acquire(KLOCK_MFS);
        int ino = g_fd_ino[idx];
        if (g_inodes[ino].type == FT_DEV) { klock_release(KLOCK_MFS); kirq_restore(irq); return 0; }
        int flags = g_fd_flags[idx];
        int bytes_mode = (flags & O_BYTES) ? 1 :
                         (flags & O_WORDS) ? 0 : mfs_is_bytes_file(ino);
        int got = bytes_mode
            ? mfs_read_bytes(ino, g_fd_pos[idx], buf, len)
            : mfs_read_at(ino, g_fd_pos[idx], (int *)buf, len);
        if (got > 0) g_fd_pos[idx] += got;
        klock_release(KLOCK_MFS);
        kirq_restore(irq);
        return got;
    }
    return -1;
}

int ksys_write_fd(int fd, const char *buf, int len) {
    if (fd < 0 || fd >= MAX_FDS || len <= 0) return -1;
    int ts = cur_task_slot();
    int idx = fd_idx(ts, fd);
    int t = g_fd_type[idx];
    if (t == FD_NONE) return -1;
    if (t == FD_NULL) return len;
    if (t == FD_CONSOLE || t == FD_TTY) {
        int irq = kirq_save();
        klock_acquire(KLOCK_UART);
        int i;
        for (i = 0; i < len; i++) putc(buf[i]);
        klock_release(KLOCK_UART);
        kirq_restore(irq);
        return len;
    }
    if (t == FD_PTY_M) {
        int irq = kirq_save();
        klock_acquire(KLOCK_SYS);
        int p = g_fd_pipe[idx];
        if (pty_m_get(p, 7) <= 0 || pty_m_get(p, 11)) { klock_release(KLOCK_SYS); kirq_restore(irq); return -1; }
        char *ib = pty_in_buf(p);
        int cap = pty_in_cap();
        int it = pty_m_get(p, 1);
        int ic = pty_m_get(p, 2);
        int put = 0;
        while (put < len && ic < cap) {
            ib[it] = buf[put++];
            it = (it + 1) % cap;
            ic++;
        }
        pty_m_set(p, 1, it);
        pty_m_set(p, 2, ic);
        if (put > 0) wake_chan_any(WCHAN_PTY_IN(p));
        klock_release(KLOCK_SYS);
        kirq_restore(irq);
        return put;
    }
    if (t == FD_SOCK) {
        return net_sock_write(g_fd_pipe[idx], buf, len);
    }
    if (t == FD_PTY_S) {
        int p = g_fd_pipe[idx];
        int cap = pty_out_cap();
        int on_ap = (hw_core_id() != 0);
        int put = 0;
        while (put < len) {
            int irq = kirq_save();
            klock_acquire(KLOCK_SYS);
            if (pty_m_get(p, 6) <= 0) {
                klock_release(KLOCK_SYS);
                kirq_restore(irq);
                return (put > 0) ? put : -1;
            }
            int oc = pty_m_get(p, 5);
            if (oc < cap) {
                char *ob = pty_out_buf(p);
                int ot = pty_m_get(p, 4);
                while (put < len && oc < cap) {
                    ob[ot] = buf[put++];
                    ot = (ot + 1) % cap;
                    oc++;
                }
                pty_m_set(p, 4, ot);
                pty_m_set(p, 5, oc);
                klock_release(KLOCK_SYS);
                kirq_restore(irq);
                continue;
            }
            klock_release(KLOCK_SYS);
            if (!g_preempt_active && !on_ap) {
                kirq_restore(irq);
                break;
            }
            if (on_ap) {
                kirq_restore(irq);
                if (smp_check_killed()) return (put > 0) ? put : -4;
                int w;
                for (w = 0; w < 64; w++) {}
                continue;
            }
            if (proc_get_sig_pend(g_cur_pid) & ~proc_get_sig_mask(g_cur_pid)) {
                kirq_restore(irq);
                return (put > 0) ? put : -4;
            }
            kirq_restore(irq);
            proc_block_on(WCHAN_PTY_OUT(p));
        }
        return put;
    }
    if (t == FD_PIPE_W) {
        int pid = g_fd_pipe[idx];
        int cap = pipe_cap();
        int on_ap = (hw_core_id() != 0);
        int put = 0;
        while (put < len) {
            int irq = kirq_save();
            klock_acquire(KLOCK_SYS);
            if (pipe_m_get(pid, 3) <= 0) {
                klock_release(KLOCK_SYS);
                if (!on_ap && g_preempt_active) {
                    int pend = proc_get_sig_pend(g_cur_pid);
                    proc_set_sig_pend(g_cur_pid, pend | (1 << KSIG_PIPE));
                }
                kirq_restore(irq);
                return (put > 0) ? put : -32; /* -EPIPE */
            }
            int pc = pipe_m_get(pid, 2);
            if (pc < cap) {
                char *pbuf = pipe_buf_ptr(pid);
                int pt = pipe_m_get(pid, 1);
                while (put < len && pc < cap) {
                    pbuf[pt] = buf[put++];
                    pt = (pt + 1) % cap;
                    pc++;
                }
                pipe_m_set(pid, 1, pt);
                pipe_m_set(pid, 2, pc);
                wake_chan_any(WCHAN_PIPE_R(pid));
                klock_release(KLOCK_SYS);
                kirq_restore(irq);
                continue;
            }
            klock_release(KLOCK_SYS);
            if (!on_ap && (!g_preempt_active || !pipe_other_task_has(pid, FD_PIPE_R, ts))) {
                kirq_restore(irq);
                break;
            }
            if (on_ap) {
                kirq_restore(irq);
                if (smp_check_killed()) return (put > 0) ? put : -4;
                int w;
                for (w = 0; w < 64; w++) {}
                continue;
            }
            if (proc_get_sig_pend(g_cur_pid) & ~proc_get_sig_mask(g_cur_pid)) {
                kirq_restore(irq);
                return (put > 0) ? put : -4;
            }
            proc_block_on(WCHAN_PIPE_W(pid));
            kirq_restore(irq);
        }
        return put;
    }
    if (t == FD_FILE) {
        int irq = kirq_save();
        klock_acquire(KLOCK_MFS);
        int ino = g_fd_ino[idx];
        if (g_inodes[ino].type == FT_DEV) { klock_release(KLOCK_MFS); kirq_restore(irq); return len; }
        if (g_fd_pos[idx] == 0 && len >= 1 &&
            (buf[0] == MEXE_MAGIC || buf[0] == MEXE_MAGIC_SH || buf[0] == MEXE_MAGIC_RES)) {
            g_inodes[ino].type = FT_BIN;
        }
        int put = mfs_write_bytes(ino, g_fd_pos[idx], buf, len);
        if (put > 0) g_fd_pos[idx] += put;
        klock_release(KLOCK_MFS);
        kirq_restore(irq);
        return put;
    }
    return -1;
}

static void fill_mstat(int ino, mstat_t *st) {
    st->type = g_inodes[ino].type;
    st->size = g_inodes[ino].size;
    st->ino  = ino;
    st->mode = mfs_ino_mode(ino);
    st->uid  = mfs_ino_uid(ino);
    st->gid  = mfs_ino_gid(ino);
}

static int ksys_stat(const char *path, mstat_t *st) {
    int ino = mfs_resolve(cur_cwd(), path);
    if (ino < 0 || !st) return (ino == -40) ? -40 : -1;
    fill_mstat(ino, st);
    return 0;
}

static int ksys_lstat(const char *path, mstat_t *st) {
    int ino = mfs_resolve_nofollow(cur_cwd(), path);
    if (ino < 0 || !st) return (ino == -40) ? -40 : -1;
    fill_mstat(ino, st);
    return 0;
}

static int ksys_readdir(const char *dir_path, int idx, char *name_out) {
    int cwd = cur_cwd();
    int dir = (dir_path && dir_path[0]) ? mfs_resolve(cwd, dir_path) : cwd;
    if (dir < 0 || g_inodes[dir].type != FT_DIR) return -1;
    int seen = 0, i;
    for (i = 1; i < MFS_MAX_INODES; i++) {
        if (g_inodes[i].used && g_inodes[i].parent == dir) {
            if (seen == idx) {
                if (name_out) mfs_ino_get_name(i, name_out);
                return (g_inodes[i].type & 7) | ((g_inodes[i].size & 0xFFFF) << 3) | ((i & 0xFFF) << 19);
            }
            seen++;
        }
    }
    return -1;
}

int g_exit_fp_cur;

static int call_mexe_unwindable(int addr) {
    int prev_fp = g_exit_fp_cur;
    (void)&prev_fp;
    asm("    #FP ~> _g_g_exit_fp_cur");
    int rc = call_addr(addr);
    g_exit_fp_cur = prev_fp;
    return rc;
}

int ksys_call_mexe(int entry) {
    return call_mexe_unwindable(entry);
}

static void ksys_do_exit(int code) {
    if (g_exit_fp_cur) {
        asm("    #FP+2 ~> RA");
        asm("    #_g_g_exit_fp_cur ~> FP");
        asm("    #FP-1 ~> _g_g_exit_fp_cur");
        asm("    #FP ~> SP");
        asm("    POP FP");
        asm("    POP RP");
        asm("    RET");
    }
    if (g_preempt_active && g_cur_pid > 0) {
        proc_set_state(g_cur_pid, PROC_FREE);
        poke(MMIO_INT_ENABLE, 1);
        poke(MMIO_INT_TRIG, 1);
        while (1) {}
    }
    (void)code;
}

/* Stage path/argv into pinned SHRAM Bank 0 arena (0x1C000..0x1CFFF) so
 * child processes in remapped USER_WIN_A always see valid argv pointers. */
static int stage_alloc(void) {
    int irq = kirq_save();
    klock_acquire(KLOCK_SYS);
    int i;
    int owner = (hw_core_id() != 0) ? smp_cur_pid() : g_cur_pid;
    for (i = 0; i < STAGE_DEPTHS; i++) {
        if (!stage_used_get(i)) {
            stage_used_set(i, 1);
            stage_own_set(i, owner);
            klock_release(KLOCK_SYS);
            kirq_restore(irq);
            return i;
        }
    }
    klock_release(KLOCK_SYS);
    kirq_restore(irq);
    return -1;
}

static void stage_free(int d) {
    if (d < 0 || d >= STAGE_DEPTHS) return;
    int irq = kirq_save();
    klock_acquire(KLOCK_SYS);
    stage_used_set(d, 0);
    stage_own_set(d, 0);
    klock_release(KLOCK_SYS);
    kirq_restore(irq);
}

static char **stage_ptrs(int d) {
    return (char **)(SHRAM_BASE + STAGE_SH_OFF + d * STAGE_WORDS);
}

static char *stage_pool(int d) {
    return (char *)(SHRAM_BASE + STAGE_SH_OFF + d * STAGE_WORDS + STAGE_ARGV_MAX);
}

static int ksys_resolve_bin(const char *path) {
    if (!path || !path[0]) return -1;
    int ino = mfs_resolve(cur_cwd(), path);
    if (ino > 0 && g_inodes[ino].type == FT_BIN) return ino;
    if (strchr(path, '/') >= 0) return ino;
    const char *path_env = kenv_get("PATH");
    if (!path_env || !path_env[0]) path_env = "/bin";
    char cand[64];
    int pi = 0;
    while (path_env[pi]) {
        int cl = 0;
        while (path_env[pi] && path_env[pi] != ':' && cl < 40) cand[cl++] = path_env[pi++];
        if (path_env[pi] == ':') pi++;
        if (cl > 0 && cand[cl - 1] != '/' && cl < 62) cand[cl++] = '/';
        int k = 0;
        while (path[k] && cl < 63) cand[cl++] = path[k++];
        cand[cl] = 0;
        int t = mfs_resolve(0, cand);
        if (t > 0 && g_inodes[t].type == FT_BIN) return t;
    }
    return -1;
}

static void reap_record_status(int pid, int status) {
    int irq = kirq_save();
    int i, slot = -1;
    klock_acquire(KLOCK_SYS);
    for (i = 0; i < REAP_MAX; i++) {
        if (!REAP_VALID(i)) { slot = i; break; }
    }
    if (slot < 0) {
        klock_release(KLOCK_SYS);
        kirq_restore(irq);
        return;
    }
    int parent;
    if (pid > 0 && pid < proc_max()) parent = proc_get_ppid(pid);
    else if (hw_core_id()) parent = smp_cur_pid();
    else parent = g_cur_pid;
    poke(REAP_PARENT_ADDR(slot), parent);
    poke(REAP_STATUS_ADDR(slot), status);
    poke(REAP_PID_ADDR(slot), pid);
    klock_release(KLOCK_SYS);
    proc_wake_chan(WCHAN_WAIT);
    kirq_restore(irq);
}

static void reap_record(int pid, int rc) {
    reap_record_status(pid, (rc & 0xFF) << 8);
}

static void shm_detach_task(int ts) {
    int s;
    for (s = 0; s < MAX_SHM; s++) {
        int cnt = g_shm_task_ref[ts * MAX_SHM + s];
        if (cnt > 0) {
            g_shm_task_ref[ts * MAX_SHM + s] = 0;
            g_shm_refs[s] -= cnt;
            if (g_shm_refs[s] <= 0) {
                g_shm_refs[s] = 0;
                if (g_shm_unlink[s] && g_shm_bank[s] >= VMM_USER_FIRST) {
                    vmm_bank_free(g_shm_bank[s]);
                    g_shm_bank[s] = 0;
                    g_shm_key[s] = 0;
                    g_shm_unlink[s] = 0;
                }
            }
        }
    }
}

static int ksys_shm(int op, int a1, int a2) {
    int ts = cur_task_slot();
    int s;
    if (op == SHM_OP_OPEN) {
        if (a1 == 0) return -22;
        for (s = 0; s < MAX_SHM; s++) {
            if (g_shm_bank[s] >= VMM_USER_FIRST && g_shm_key[s] == a1 && !g_shm_unlink[s]) return s;
        }
        for (s = 0; s < MAX_SHM; s++) {
            if (g_shm_bank[s] == 0) {
                int b = vmm_bank_alloc(VMM_OWNER_SHM);
                if (b < 0) return -12;
                g_shm_key[s] = a1;
                g_shm_bank[s] = b;
                g_shm_unlink[s] = 0;
                g_shm_refs[s] = 0;
                return s;
            }
        }
        return -12;
    }
    if (op == SHM_OP_ATTACH) {
        if (a1 < 0 || a1 >= MAX_SHM || g_shm_bank[a1] < VMM_USER_FIRST) return -22;
        int addr = vmm_map_user_bank_owned(a2, g_shm_bank[a1], VMM_OWNER_SHM);
        if (addr == 0) return -13;
        g_shm_refs[a1]++;
        g_shm_task_ref[ts * MAX_SHM + a1]++;
        return addr;
    }
    if (op == SHM_OP_DETACH) {
        if (a1 < 0 || a1 >= MAX_SHM || g_shm_bank[a1] < VMM_USER_FIRST) return -22;
        if (g_shm_task_ref[ts * MAX_SHM + a1] > 0) g_shm_task_ref[ts * MAX_SHM + a1]--;
        if (g_shm_refs[a1] > 0) g_shm_refs[a1]--;
        if (g_shm_refs[a1] == 0 && g_shm_unlink[a1]) {
            vmm_bank_free(g_shm_bank[a1]);
            g_shm_bank[a1] = 0;
            g_shm_key[a1] = 0;
            g_shm_unlink[a1] = 0;
        }
        return 0;
    }
    if (op == SHM_OP_UNLINK) {
        for (s = 0; s < MAX_SHM; s++) {
            if (g_shm_bank[s] >= VMM_USER_FIRST && g_shm_key[s] == a1) {
                g_shm_unlink[s] = 1;
                if (g_shm_refs[s] <= 0) {
                    vmm_bank_free(g_shm_bank[s]);
                    g_shm_bank[s] = 0;
                    g_shm_key[s] = 0;
                    g_shm_unlink[s] = 0;
                }
                return 0;
            }
        }
        return -2;
    }
    return -22;
}

static void maybe_stop_preempt(void) {
    if (g_cur_pid == 0 && g_preempt_active && proc_count_active() == 0) {
        proc_preempt_stop();
        proc_set_sh_off(0, 0);
    }
}

void ksys_on_preempt_exit(int pid) {
    int i, ts = -1, slot = -1;
    int have_status = 0;
    for (i = 0; i < REAP_MAX; i++)
        if (REAP_PID(i) == pid) { have_status = 1; break; }
    if (!have_status) {
        int sig = proc_get_exit_sig(pid);
        reap_record_status(pid, sig ? (sig & 0x7F) : 0);
    }
    for (i = 1; i < proc_max(); i++)
        if (proc_get_ppid(i) == pid) proc_set_ppid(i, 0);
    for (i = 0; i < REAP_MAX; i++)
        if (REAP_VALID(i) && REAP_PARENT(i) == pid) poke(REAP_PARENT_ADDR(i), 0);
    for (i = 0; i < SMP_RQ_SLOTS; i++)
        if (peek(SMP_PARENTS + i) == pid) poke(SMP_PARENTS + i, 0);
    for (i = 0; i < PREEMPT_MAX_TASKS; i++) {
        if (g_ptask_pid[i] == pid) {
            ts = i;
            slot = g_ptask_slot[i];
            break;
        }
    }
    if (ts >= 0) {
        int fd;
        for (fd = 0; fd < MAX_FDS; fd++) {
            ksys_close_task(ts + 1, fd);
        }
        shm_detach_task(ts + 1);
        for (i = 0; i < KSIG_NSIG; i++) g_sig_handlers[(ts + 1) * KSIG_NSIG + i] = KSIG_DFL;
        g_in_sig_deliver[ts + 1] = 0;
        g_task_service[ts + 1] = 0;
        g_task_cwd[ts + 1] = 0;
        g_task_argc[ts + 1] = 0;
        g_task_argv[ts + 1] = (char **)0;
        g_ptask_pid[ts] = 0;
        g_ptask_slot[ts] = 0;
    }
    if (g_hw.shram_words >= 0x140000) poke(C0REQ_BASE + 6, proc_count_active());
    proc_set_sh_off(pid, 0);
    proc_clear_name(pid);
    res_release_pid(pid + 1);
    if (slot >= 0) mexe_free_slot(slot);
    klock_acquire(KLOCK_SYS);
    for (i = 0; i < MEX2_MAX_SLOTS; i++) {
        if (mex2_own_get(i) == pid) {
            mex2_pid_set(i, 0);
            mex2_own_set(i, 0);
            mex2_name_ptr(i)[0] = 0;
        }
    }
    for (i = 0; i < STAGE_DEPTHS; i++) {
        if (stage_own_get(i) == pid) {
            stage_used_set(i, 0);
            stage_own_set(i, 0);
        }
    }
    klock_release(KLOCK_SYS);
    for (i = VMM_USER_FIRST; i < VMM_NUM_BANKS; i++) {
        if (vmm_bank_owner_get(i) == pid + 1) vmm_bank_free(i);
    }
    proc_wake_chan(WCHAN_WAIT);
}

static void preempt_mexe_trampoline(void) {
    int pid = g_cur_pid;
    int ts = -1, i;
    for (i = 0; i < PREEMPT_MAX_TASKS; i++) {
        if (g_ptask_pid[i] == pid) { ts = i; break; }
    }
    int rc = 0;
    if (ts >= 0) {
        char **av = (char **)ptask_base(ts);
        ksys_set_argv(g_ptask_argc[ts], av);
        rc = call_mexe_unwindable(g_ptask_entry[ts]);
    }
    proc_irq_mask();
    reap_record(pid, rc);
    ksys_on_preempt_exit(pid);
    proc_irq_unmask();
}

/* SMP context helpers (0x1D800..0x1DBFF, 8 * 128w) */
static int smp_ctx_base(int idx) {
    return SMP_CTX_BASE + idx * SMP_CTX_WORDS;
}

static void smp_ctx_free(int idx) {
    if (idx < 0 || idx >= SMP_CTX_SLOTS || g_hw.shram_words < 0x140000) return;
    int irq = kirq_save();
    klock_acquire(KLOCK_SYS);
    poke(smp_ctx_base(idx) + 0, 0);
    klock_release(KLOCK_SYS);
    kirq_restore(irq);
}

static void smp_ctx_release_fds(int idx) {
    if (idx < 0 || idx >= SMP_CTX_SLOTS || g_hw.shram_words < 0x140000) return;
    int cb = smp_ctx_base(idx);
    int fd;
    klock_acquire(KLOCK_SYS);
    for (fd = 0; fd < 3; fd++) {
        int fb = cb + 8 + fd * 4;
        int t = peek(fb + 0);
        int p = peek(fb + 3);
        if (t == FD_PIPE_R) {
            int r = pipe_m_get(p, 3);
            if (r > 0) pipe_m_set(p, 3, r - 1);
            wake_chan_any(WCHAN_PIPE_W(p));
            if (pipe_m_get(p, 3) == 0 && pipe_m_get(p, 4) == 0) {
                pipe_m_set(p, 5, 0);
                pipe_m_set(p, 0, 0); pipe_m_set(p, 1, 0); pipe_m_set(p, 2, 0);
            }
        } else if (t == FD_PIPE_W) {
            int w = pipe_m_get(p, 4);
            if (w > 0) pipe_m_set(p, 4, w - 1);
            wake_chan_any(WCHAN_PIPE_R(p));
            if (pipe_m_get(p, 3) == 0 && pipe_m_get(p, 4) == 0) {
                pipe_m_set(p, 5, 0);
                pipe_m_set(p, 0, 0); pipe_m_set(p, 1, 0); pipe_m_set(p, 2, 0);
            }
        } else if (t == FD_PTY_M) {
            int m = pty_m_get(p, 6);
            if (m > 0) pty_m_set(p, 6, m - 1);
            wake_chan_any(WCHAN_PTY_IN(p));
            wake_chan_any(WCHAN_PTY_OUT(p));
        } else if (t == FD_PTY_S) {
            int s = pty_m_get(p, 7);
            if (s > 0) pty_m_set(p, 7, s - 1);
            wake_chan_any(WCHAN_PTY_IN(p));
            wake_chan_any(WCHAN_PTY_OUT(p));
        }
        poke(fb + 0, FD_NONE);
    }
    poke(cb + 0, 0);
    klock_release(KLOCK_SYS);
}

static int smp_ctx_alloc_copy(int argc, char **ptrs, int flags, int parent_ts) {
    if (g_hw.shram_words < 0x140000) return -1;
    if (argc > 7) return -1;
    int need = 0, i, k;
    for (i = 0; i < argc; i++) {
        if (!ptrs[i]) break;
        for (k = 0; ptrs[i][k]; k++) need++;
        need++;
    }
    if (need > 98) return -1; /* fall back to Core 0 PTASK (240w pool) */
    int irq = kirq_save();
    klock_acquire(KLOCK_SYS);
    int idx = -1;
    for (i = 0; i < SMP_CTX_SLOTS; i++) {
        if (peek(smp_ctx_base(i) + 0) == 0) { idx = i; break; }
    }
    if (idx < 0) { k_puts("[ctx full]\n"); klock_release(KLOCK_SYS); kirq_restore(irq); return -1; }
    int cb = smp_ctx_base(idx);
    poke(cb + 0, 1);
    poke(cb + 1, 0);
    poke(cb + 2, -1);
    poke(cb + 4, g_task_cwd[parent_ts]);
    poke(cb + 5, g_task_uid[parent_ts]);
    poke(cb + 6, g_task_gid[parent_ts]);
    poke(cb + 7, flags);
    poke(cb + SMP_CTX_SERVICE, g_task_service[parent_ts]);
    int inherited_priority = proc_get_prio(g_cur_pid);
    if (hw_core_id()) inherited_priority = peek(SMP_RQ_BASE + smp_cur_rq_slot() * 16 + 9) & 3;
    poke(cb + SMP_CTX_PRIORITY, inherited_priority);
    int fd;
    for (fd = 0; fd < 3; fd++) {
        int fidx = fd_idx(parent_ts, fd);
        int fb = cb + 8 + fd * 4;
        if (g_fd_type[fidx] != FD_NONE && !(g_fd_flags[fidx] & FD_FLAG_CLOEXEC)) {
            poke(fb + 0, g_fd_type[fidx]);
            poke(fb + 1, g_fd_ino[fidx]);
            poke(fb + 2, g_fd_pos[fidx]);
            poke(fb + 3, g_fd_pipe[fidx]);
            fd_ref_inc(fidx);
        } else {
            poke(fb + 0, FD_NONE);
            poke(fb + 1, 0);
            poke(fb + 2, 0);
            poke(fb + 3, 0);
        }
    }
    char **dst_av = (char **)(cb + 20);
    char *dst_pool = (char *)(cb + 28);
    int ppos = 0, nac = 0;
    for (i = 0; i < argc && nac < 7; i++) {
        const char *s = ptrs[i];
        if (!s) break;
        dst_av[nac++] = dst_pool + ppos;
        for (k = 0; s[k] && ppos < 98; k++) dst_pool[ppos++] = s[k];
        dst_pool[ppos++] = 0;
    }
    dst_av[nac] = (char *)0;
    poke(cb + 3, nac);
    klock_release(KLOCK_SYS);
    kirq_restore(irq);
    return idx;
}

void ksys_ap_enter(int ctx_idx) {
    int fd;
    g_task_service[0] = 0;
    for (fd = 0; fd < MAX_FDS; fd++) {
        int i = fd_idx(0, fd);
        g_fd_type[i] = FD_NONE;
        g_fd_ino[i] = 0;
        g_fd_pos[i] = 0;
        g_fd_flags[i] = 0;
        g_fd_pipe[i] = 0;
    }
    for (fd = 0; fd < KSIG_NSIG; fd++) g_sig_handlers[fd] = KSIG_DFL;
    g_in_sig_deliver[0] = 0;
    if (ctx_idx < 0 || ctx_idx >= SMP_CTX_SLOTS || g_hw.shram_words < 0x140000) {
        ksys_reset_stdio();
        g_cwd = 0;
        g_task_cwd[0] = 0;
        g_task_uid[0] = 0;
        g_task_gid[0] = 0;
        g_task_argc[0] = 0;
        g_task_argv[0] = (char **)0;
        return;
    }
    int cb = smp_ctx_base(ctx_idx);
    g_cwd = peek(cb + 4);
    g_task_cwd[0] = g_cwd;
    g_task_uid[0] = peek(cb + 5);
    g_task_gid[0] = peek(cb + 6);
    g_task_service[0] = peek(cb + SMP_CTX_SERVICE);
    g_task_argc[0] = peek(cb + 3);
    g_task_argv[0] = (char **)(cb + 20);
    for (fd = 0; fd < 3; fd++) {
        int fb = cb + 8 + fd * 4;
        int i = fd_idx(0, fd);
        g_fd_type[i] = peek(fb + 0);
        g_fd_ino[i]  = peek(fb + 1);
        g_fd_pos[i]  = peek(fb + 2);
        g_fd_pipe[i] = peek(fb + 3);
        g_fd_flags[i] = 0;
    }
}

void ksys_ap_exit(int ctx_idx, int mex2_slot) {
    int fd;
    klock_acquire(KLOCK_SYS);
    for (fd = 0; fd < MAX_FDS; fd++) {
        ksys_close_task(0, fd);
    }
    klock_release(KLOCK_SYS);
    ksys_reset_stdio();
    g_task_argc[0] = 0;
    g_task_argv[0] = (char **)0;
    int ap_pid = smp_cur_pid();
    if (ap_pid > 0) {
        int i;
        for (i = VMM_USER_FIRST; i < VMM_NUM_BANKS; i++) {
            if (vmm_bank_owner_get(i) == ap_pid + 1) vmm_bank_free(i);
        }
    }
    g_task_service[0] = 0;
    if (mex2_slot >= 0) mexe_free_slot(mex2_slot);
    if (ctx_idx >= 0) smp_ctx_free(ctx_idx);
}

static int mexe_max_slots(void);

static int smp_any_mex2_active(void) {
    int fs = mexe_first_concurrent_slot();
    int i;
    for (i = fs; i < MEX2_MAX_SLOTS; i++) {
        if (mex2_pid_get(i) != 0) return 1;
    }
    for (i = 0; i < SMP_RQ_SLOTS; i++) {
        int b = SMP_RQ_BASE + i * 16;
        int st = peek(b + 0);
        if ((st == SMP_TASK_READY || st == SMP_TASK_RUNNING) && peek(b + 2) == SMP_KIND_MEX2) return 1;
    }
    return 0;
}

static int smp_count_preempt_active(void) {
    int i, cnt = 0;
    for (i = 0; i < SMP_RQ_SLOTS; i++) {
        int b = SMP_RQ_BASE + i * 16;
        int st = peek(b + 0);
        if ((st == SMP_TASK_READY || st == SMP_TASK_RUNNING) &&
            peek(b + 2) == SMP_KIND_MEX2 &&
            (peek(b + 10) & SMP_M10_PREEMPT) != 0 &&
            (peek(b + 10) & SMP_M10_NOWAIT) == 0) {
            cnt++;
        }
    }
    return cnt;
}

static int smp_find_idle_ap(void) {
    if (g_hw.n_cores <= 1 || g_hw.shram_words < 0x140000) return -1;
    int nc = g_hw.n_cores;
    if (nc > SMP_MAX_CORES) nc = SMP_MAX_CORES;
    int idle = 0, queued = 0, cid, i;
    for (cid = 1; cid < nc; cid++) {
        if (smp_core_state(cid) == SMP_CORE_IDLE) idle++;
    }
    if (idle <= 0) return -1;
    for (i = 0; i < SMP_RQ_SLOTS; i++) {
        if (peek(SMP_RQ_BASE + i * 16 + 0) == SMP_TASK_READY) queued++;
    }
    return (idle > queued) ? 1 : -1;
}

static int smp_spawn_mex2_ctx(int ino, int argc, char **ptrs, int ctx_flags) {
    if (g_hw.n_cores <= 1 || g_hw.shram_words < 0x140000) return -1;
    int parent_ts = cur_task_slot();
    int ctx_idx = smp_ctx_alloc_copy(argc, ptrs, ctx_flags, parent_ts);
    if (ctx_idx < 0) return -1;

    int first_slot = mexe_first_concurrent_slot();
    int max_s = mexe_max_slots();
    int irq = kirq_save();
    klock_acquire(KLOCK_SYS);
    int mslot = -1, i;
    for (i = first_slot; i < max_s; i++) {
        if (mex2_pid_get(i) == 0) { mslot = i; break; }
    }
    if (mslot >= 0) mex2_pid_set(mslot, -1); /* reserve slot */
    klock_release(KLOCK_SYS);
    kirq_restore(irq);

    if (mslot < 0) {
        smp_ctx_release_fds(ctx_idx);
        return -1;
    }

    int entry = 0;
    if (mexe_load_slot(ino, mslot, &entry) < 0) {
        mexe_free_slot(mslot);
        smp_ctx_release_fds(ctx_idx);
        return -1;
    }
    poke(smp_ctx_base(ctx_idx) + 2, mslot);

    char pname[16];
    mfs_ino_get_name(ino, pname);
    int spid = 0;
    int rq_slot = smp_spawn_mex2_ex(entry, mexe_slot_sh_off(mslot), mslot, ctx_idx, pname, &spid);
    if (rq_slot < 0) {
        mexe_free_slot(mslot);
        smp_ctx_release_fds(ctx_idx);
        return -1;
    }
    irq = kirq_save();
    klock_acquire(KLOCK_SYS);
    if (mex2_pid_get(mslot) != 0) mex2_own_set(mslot, spid);
    klock_release(KLOCK_SYS);
    kirq_restore(irq);
    return spid;
}

static int ksys_spawn_preempt_c0(int ino, int argc, char **ptrs, int flags, int src_ctx) {
    proc_irq_mask();
    int inherited_service = src_ctx >= 0 ? peek(smp_ctx_base(src_ctx) + SMP_CTX_SERVICE) : g_task_service[cur_task_slot()];
    if (inherited_service && (peek(SMP_SERVICE_STOPPING) & (1 << (inherited_service - 1)))) {
        proc_irq_unmask(); return -4;
    }
    int ts = -1, i;
    for (i = 0; i < PREEMPT_MAX_TASKS; i++) {
        if (g_ptask_pid[i] == 0) { ts = i; break; }
    }
    if (ts < 0) { proc_irq_unmask(); return -11; }

    int first_slot = mexe_first_concurrent_slot();
    int max_s = mexe_max_slots();
    klock_acquire(KLOCK_SYS);
    int slot = -1;
    for (i = first_slot; i < max_s; i++) {
        if (mex2_pid_get(i) == 0) { slot = i; break; }
    }
    if (slot >= 0) mex2_pid_set(slot, -1); /* reserve */
    klock_release(KLOCK_SYS);
    if (slot < 0) { proc_irq_unmask(); return -11; }

    int entry = 0;
    if (mexe_load_slot(ino, slot, &entry) < 0) {
        mexe_free_slot(slot);
        proc_irq_unmask();
        return -8;
    }

    int pbase = ptask_base(ts);
    int pamax = ptask_argv_max();
    int ppmax = ptask_pool_max();
    char **dst_av = (char **)pbase;
    char *dst_pool = (char *)(pbase + pamax);
    int ppos = 0, nac = 0;
    for (i = 0; i < argc && nac < pamax - 1; i++) {
        const char *s = ptrs[i];
        if (!s) break;
        char *dst = dst_pool + ppos;
        int k = 0;
        while (s[k] && ppos < ppmax - 2) dst_pool[ppos++] = s[k++];
        dst_pool[ppos++] = 0;
        dst_av[nac++] = dst;
    }
    dst_av[nac] = (char *)0;

    char pname[16];
    mfs_ino_get_name(ino, pname);
    int sh_off = mexe_slot_sh_off(slot);
    int priority = PRIO_NORMAL;
    if (flags & SPAWN_SERVICE) priority = (flags >> 16) & 3;
    else if (src_ctx >= 0) priority = peek(smp_ctx_base(src_ctx) + SMP_CTX_PRIORITY);
    else if (g_task_service[cur_task_slot()]) priority = proc_get_prio(g_cur_pid);
    int pid = proc_spawn_ex(pname, fn_addr(preempt_mexe_trampoline), priority, sh_off);
    if (pid <= 0) {
        mexe_free_slot(slot);
        proc_irq_unmask();
        return -11;
    }

    int child_ts = ts + 1;
    int fd;
    if (src_ctx >= 0 && g_hw.shram_words >= 0x140000) {
        int cb = smp_ctx_base(src_ctx);
        for (fd = 0; fd < MAX_FDS; fd++) {
            int cidx = fd_idx(child_ts, fd);
            g_fd_type[cidx] = FD_NONE;
            g_fd_ino[cidx] = 0;
            g_fd_pos[cidx] = 0;
            g_fd_flags[cidx] = 0;
            g_fd_pipe[cidx] = 0;
        }
        for (fd = 0; fd < 3; fd++) {
            int fb = cb + 8 + fd * 4;
            int cidx = fd_idx(child_ts, fd);
            g_fd_type[cidx] = peek(fb + 0);
            g_fd_ino[cidx]  = peek(fb + 1);
            g_fd_pos[cidx]  = peek(fb + 2);
            g_fd_pipe[cidx] = peek(fb + 3);
            g_fd_flags[cidx] = 0;
        }
        g_task_cwd[child_ts] = peek(cb + 4);
        g_task_uid[child_ts] = peek(cb + 5);
        g_task_gid[child_ts] = peek(cb + 6);
    } else {
        /* Clone parent FD table (skipping FD_FLAG_CLOEXEC) and CWD into child task slot */
        int parent_ts = cur_task_slot();
        klock_acquire(KLOCK_SYS);
        for (fd = 0; fd < MAX_FDS; fd++) {
            int cidx = fd_idx(child_ts, fd);
            int pidx = fd_idx(parent_ts, fd);
            g_fd_type[cidx] = FD_NONE;
            g_fd_ino[cidx] = 0;
            g_fd_pos[cidx] = 0;
            g_fd_flags[cidx] = 0;
            g_fd_pipe[cidx] = 0;
            if (g_fd_type[pidx] != FD_NONE && !(g_fd_flags[pidx] & FD_FLAG_CLOEXEC) &&
                (!(flags & SPAWN_SERVICE) || fd < 3)) {
                g_fd_type[cidx]  = g_fd_type[pidx];
                g_fd_ino[cidx]   = g_fd_ino[pidx];
                g_fd_pos[cidx]   = g_fd_pos[pidx];
                g_fd_flags[cidx] = g_fd_flags[pidx];
                g_fd_pipe[cidx]  = g_fd_pipe[pidx];
                fd_ref_inc(cidx);
            }
        }
        klock_release(KLOCK_SYS);
        g_task_cwd[child_ts] = cur_cwd();
        g_task_uid[child_ts] = g_task_uid[parent_ts];
        g_task_gid[child_ts] = g_task_gid[parent_ts];
    }
    g_task_service[child_ts] = (flags & SPAWN_SERVICE) ? ((flags >> 8) & 255) :
        (src_ctx >= 0 ? peek(smp_ctx_base(src_ctx) + SMP_CTX_SERVICE) : g_task_service[cur_task_slot()]);
    g_task_argc[child_ts] = 0;
    g_task_argv[child_ts] = (char **)0;

    int caller_sh_off = g_win_off[USER_WIN_A];
    if (g_cur_pid == 0 && !g_preempt_active) proc_set_sh_off(0, caller_sh_off);
    g_ptask_pid[ts] = pid;
    g_ptask_slot[ts] = slot;
    g_ptask_entry[ts] = entry;
    g_ptask_argc[ts] = nac;
    if (g_hw.shram_words >= 0x140000) poke(C0REQ_BASE + 6, proc_count_active());
    klock_acquire(KLOCK_SYS);
    mex2_own_set(slot, pid);
    klock_release(KLOCK_SYS);

    (void)flags;
    if (!g_preempt_active) {
        proc_preempt_start(4000);
    } else {
        proc_irq_unmask();
    }
    return pid;
}

static void smp_poll_c0_spawn_req(void) {
    if (g_hw.shram_words < 0x140000 || hw_core_id() != 0) return;
    if (peek(C0REQ_BASE + 0) != 1) return;
    int ino = peek(C0REQ_BASE + 1);
    int cidx = peek(C0REQ_BASE + 2);
    int fl = peek(C0REQ_BASE + 3);
    int cb = smp_ctx_base(cidx);
    int ac = peek(cb + 3);
    char **av = (char **)(cb + 20);
    int pid = ksys_spawn_preempt_c0(ino, ac, av, fl, cidx);
    if (pid <= 0) {
        smp_ctx_release_fds(cidx);
    } else {
        smp_ctx_free(cidx);
    }
    if (pid > 0) proc_set_ppid(pid, peek(C0REQ_BASE + 7));
    poke(C0REQ_BASE + 4, pid);
    poke(C0REQ_BASE + 0, 2);
}

static void ksys_gui_coord_loop(int caller_sh_off, int on_ap) {
    int has_sh = (g_hw.shram_words >= 0x140000);
    if (!on_ap && has_sh) poke(C0REQ_BASE + 5, 1);
    while (smp_count_preempt_active() > 0 ||
           (on_ap ? (has_sh && peek(C0REQ_BASE + 6) > 0) : (proc_count_active() > 0))) {
        if (on_ap) {
            if (peek(SMP_SHUTDOWN) != 0 || smp_check_killed()) break;
        } else {
            smp_poll_c0_spawn_req();
        }
        if (!on_ap && g_preempt_active) proc_yield();
        else {
            int w;
            for (w = 0; w < 64; w++) {}
        }
    }
    if (!on_ap) {
        if (has_sh) poke(C0REQ_BASE + 5, 0);
        if (g_preempt_active) {
            proc_preempt_stop();
            proc_set_sh_off(0, 0);
        }
    }
    vmm_map_win(USER_WIN_A, TILE_SHRAM, caller_sh_off);
}

static int ksys_spawn_preempt(int ino, int argc, char **ptrs, int flags) {
    int on_ap = (hw_core_id() != 0);
    int caller_is_root = (!on_ap && g_cur_pid == 0 && !g_preempt_active) ||
                         (on_ap && !smp_cur_is_preempt());
    int caller_sh_off = g_win_off[USER_WIN_A];

    /* Path 1: dispatch onto an idle AP core (true multi-core GUI execution!) */
    if (!(flags & SPAWN_CORE0) && smp_find_idle_ap() > 0) {
        int cfl = SMP_CTX_F_PREEMPT | ((flags & SPAWN_NOWAIT) ? SMP_CTX_F_NOWAIT : 0);
        int spid = smp_spawn_mex2_ctx(ino, argc, ptrs, cfl);
        if (spid > 0) {
            if (caller_is_root && !(flags & SPAWN_NOWAIT)) {
                ksys_gui_coord_loop(caller_sh_off, on_ap);
            }
            vmm_map_win(USER_WIN_A, TILE_SHRAM, caller_sh_off);
            return spid;
        }
    }

    /* Path 2: all AP cores busy and caller is on an AP -> relay to Core 0 */
    if (on_ap) {
        if (g_hw.shram_words < 0x140000) return -11;
        int cidx = smp_ctx_alloc_copy(argc, ptrs, 0, 0);
        if (cidx < 0) return -11;
        klock_acquire(KLOCK_C0REQ);
        poke(C0REQ_BASE + 1, ino);
        poke(C0REQ_BASE + 2, cidx);
        poke(C0REQ_BASE + 3, flags);
        poke(C0REQ_BASE + 7, smp_cur_pid());
        poke(C0REQ_BASE + 4, 0);
        poke(C0REQ_BASE + 0, 1);
        proc_wake_chan(WCHAN_WAIT); /* wake C0 if blocked waiting for a child */
        while (peek(C0REQ_BASE + 0) != 2) {
            if (peek(SMP_SHUTDOWN) != 0 || smp_check_killed()) {
                if (peek(C0REQ_BASE + 0) == 1) {
                    poke(C0REQ_BASE + 0, 0);
                    smp_ctx_release_fds(cidx);
                }
                klock_release(KLOCK_C0REQ);
                return -4;
            }
            int w;
            for (w = 0; w < 64; w++) {}
        }
        int rpid = peek(C0REQ_BASE + 4);
        poke(C0REQ_BASE + 0, 0);
        klock_release(KLOCK_C0REQ);
        if (rpid > 0 && caller_is_root && !(flags & SPAWN_NOWAIT)) {
            ksys_gui_coord_loop(caller_sh_off, 1);
        }
        return rpid;
    }

    /* Path 3: single-core or all AP cores busy on Core 0 -> preemptive PCB */
    int pid = ksys_spawn_preempt_c0(ino, argc, ptrs, flags, -1);
    if (pid > 0 && caller_is_root && !(flags & SPAWN_NOWAIT)) {
        ksys_gui_coord_loop(caller_sh_off, 0);
    }
    return pid;
}

static int ksys_spawn(const char *path, char **argv, int flags) {
    if (!path || !path[0]) return -2;
    if (flags & SPAWN_SERVICE) {
        if (hw_core_id() != 0 || g_cur_pid != 0 ||
            ((flags >> 8) & 255) < 1 || ((flags >> 8) & 255) > SVC_MAX ||
            ((flags >> 16) & 3) > PRIO_LOW) return -1;
        res_lock();
        poke(SMP_SERVICE_STOPPING, peek(SMP_SERVICE_STOPPING) & ~(1 << (((flags >> 8) & 255) - 1)));
        res_unlock();
        flags |= SPAWN_PREEMPT | SPAWN_NOWAIT | SPAWN_CORE0;
    }
    if (g_task_service[cur_task_slot()]) {
        /* Explicit asynchronous/GUI launches may use idle AP cores. Keep
         * legacy synchronous commands on C0's process and I/O scheduler. */
        if (!(flags & SPAWN_PREEMPT)) flags |= SPAWN_CORE0;
        flags |= SPAWN_PREEMPT | SPAWN_NOWAIT;
    }
    int d = stage_alloc();
    if (d < 0) return -11;
    char **ptrs = stage_ptrs(d);
    char *pool = stage_pool(d);
    int ppos = 0;

    /* Copy path into pinned SHRAM BEFORE any USER_WIN_A remap */
    char *sp = pool + ppos;
    int i = 0;
    while (path[i] && ppos < STAGE_POOL_MAX - 2) { pool[ppos++] = path[i++]; }
    pool[ppos++] = 0;

    /* Copy argv into pinned SHRAM */
    int argc = 0;
    if (argv) {
        while (argv[argc] && argc < STAGE_ARGV_MAX - 1) {
            char *dst = pool + ppos;
            const char *src = argv[argc];
            int k = 0;
            while (src[k] && ppos < STAGE_POOL_MAX - 2) pool[ppos++] = src[k++];
            pool[ppos++] = 0;
            ptrs[argc++] = dst;
        }
    } else {
        ptrs[argc++] = sp;
    }
    ptrs[argc] = (char *)0;

    int irq = kirq_save();
    klock_acquire(KLOCK_MFS);
    int ino = ksys_resolve_bin(sp);
    int itype = (ino >= 0) ? g_inodes[ino].type : -1;
    int isize = (ino >= 0) ? g_inodes[ino].size : 0;
    int magic = 0;
    if (ino >= 0 && isize >= MEXE_HDR_WORDS) mfs_read_at(ino, 0, &magic, 1);
    klock_release(KLOCK_MFS);
    kirq_restore(irq);
    if (ino < 0) { stage_free(d); return -2; } /* -ENOENT */
    if (itype != FT_BIN) { stage_free(d); return -8; } /* -ENOEXEC */

    if (flags & SPAWN_PREEMPT) {
        int r = ksys_spawn_preempt(ino, argc, ptrs, flags);
        stage_free(d);
        return r;
    }

    /* Extract basename for job name */
    int slash = strrchr(sp, '/');
    const char *base = (slash >= 0) ? (sp + slash + 1) : sp;

    if (flags & SPAWN_BG) {
        if (g_hw.n_cores > 1 && g_hw.shram_words >= 0x140000 &&
            (magic == MEXE_MAGIC_SH || isize > 512)) {
            int spid = smp_spawn_mex2_ctx(ino, argc, ptrs, 0);
            if (spid > 0) {
                stage_free(d);
                return spid;
            }
        }
        if (isize <= 512 && magic == MEXE_MAGIC) {
            irq = kirq_save();
            klock_acquire(KLOCK_MFS);
            int slot = smp_spawn_mexe(ino, isize, base);
            klock_release(KLOCK_MFS);
            kirq_restore(irq);
            stage_free(d);
            if (slot < 0) return -11; /* -EAGAIN */
            return peek(SMP_RQ_BASE + slot * 16 + 1);
        }
        int rc = 0;
        if (mexe_exec_argv(ino, argc, ptrs, &rc) < 0) { stage_free(d); return -8; }
        stage_free(d);
        int pid = reap_next_synthetic_pid();
        reap_record(pid, rc);
        return pid;
    }

    int rc = 0;
    if (mexe_exec_argv(ino, argc, ptrs, &rc) < 0) { stage_free(d); return -8; }
    stage_free(d);
    int pid = reap_next_synthetic_pid();
    reap_record(pid, rc);
    return pid;
}

int ksys_debug_spawn(const char *path, char **argv) {
    int irq = kirq_save(), hdr[8];
    klock_acquire(KLOCK_MFS);
    int ino = ksys_resolve_bin(path);
    int n = ino < 0 ? 0 : mfs_read_at(ino, 0, hdr, 8);
    klock_release(KLOCK_MFS);
    kirq_restore(irq);
    if (ino < 0) return -2;
    if (n < 4 || hdr[2] < 0 || hdr[2] >= hdr[3] || (hdr[0] != MEXE_MAGIC_SH &&
        !(n == 8 && hdr[0] == MEXE_MAGIC_RES && (hdr[7] & MEXE_RES_F_SHRAM)))) return -8;
    return ksys_spawn(path, argv, 0);
}

static int ksys_waitpid(int pid, int *status, int options) {
    int caller = hw_core_id() ? smp_cur_pid() : g_cur_pid;
    int i, tpid;
    for (;;) {
        if (hw_core_id() == 0 && peek(C0REQ_BASE + 0) == 1)
            smp_poll_c0_spawn_req();
        /* 1. Check reaped exit table */
        int found_active = 0;
        int irq = kirq_save();
        int pmax = proc_max();
        klock_acquire(KLOCK_SYS);
        for (i = 0; i < REAP_MAX; i++) {
            if (!REAP_VALID(i)) continue;
            if (REAP_PARENT(i) >= 2048) {
                int owner_live = 0, q;
                for (q = 0; q < SMP_RQ_SLOTS; q++) {
                    int qb = SMP_RQ_BASE + q * 16;
                    if (peek(qb + 1) == REAP_PARENT(i) &&
                        (peek(qb + 0) == SMP_TASK_READY || peek(qb + 0) == SMP_TASK_RUNNING)) {
                        owner_live = 1;
                        break;
                    }
                }
                if (!owner_live) poke(REAP_PARENT_ADDR(i), 0);
            }
            if (REAP_PARENT(i) != caller) continue;
            if (pid <= 0 || REAP_PID(i) == pid) {
                int rpid = REAP_PID(i);
                if (rpid > 0 && rpid < pmax && proc_get_state(rpid) != 0) {
                    found_active = 1;
                    continue;
                }
                int wstat = REAP_STATUS(i);
                poke(REAP_PID_ADDR(i), 0);
                klock_release(KLOCK_SYS);
                kirq_restore(irq);
                maybe_stop_preempt();
                if (status) *status = wstat;
                return rpid;
            }
        }
        klock_release(KLOCK_SYS);
        kirq_restore(irq);

        /* 2. Check active / stopped preemptive tasks */
        irq = kirq_save();
        if (pid > 0) {
            if (pid < pmax && proc_get_ppid(pid) == caller) {
                int st_p = proc_get_state(pid);
                if (st_p == PROC_STOPPED && (options & WUNTRACED) && proc_get_exit_sig(pid) != 0) {
                    int ssig = proc_get_exit_sig(pid);
                    proc_set_exit_sig(pid, 0);
                    kirq_restore(irq);
                    if (status) *status = ((ssig & 0xFF) << 8) | 0x7F;
                    return pid;
                }
                if (st_p != PROC_FREE) found_active = 1;
            }
        } else {
            for (tpid = 1; tpid < pmax; tpid++) {
                if (proc_get_ppid(tpid) == caller) {
                    int st_p = proc_get_state(tpid);
                    if (st_p == PROC_STOPPED && (options & WUNTRACED) && proc_get_exit_sig(tpid) != 0) {
                        int ssig = proc_get_exit_sig(tpid);
                        proc_set_exit_sig(tpid, 0);
                        kirq_restore(irq);
                        if (status) *status = ((ssig & 0xFF) << 8) | 0x7F;
                        return tpid;
                    }
                    if (st_p != PROC_FREE) found_active = 1;
                }
            }
        }
        kirq_restore(irq);

        /* 3. Check SMP run queue */
        int my_spid = (hw_core_id() != 0) ? smp_cur_pid() : 0;
        res_lock();
        for (i = 0; i < SMP_RQ_SLOTS; i++) {
            int base = SMP_RQ_BASE + i * 16;
            int st = peek(base + 0);
            if (st == SMP_TASK_FREE) continue;
            int spid = peek(base + 1);
            if (peek(SMP_PARENTS + i) != caller) continue;
            if (my_spid > 0 && spid == my_spid) continue;
            if (pid > 0 && spid != pid) continue;
            if (st == SMP_TASK_DONE) {
                int rc = peek(base + 6);
                int sig_flag = (peek(base + 10) >> 16) & 0x7F;
                poke(base + 0, SMP_TASK_FREE);
                poke(SMP_PARENTS + i, 0);
                res_unlock();
                if (hw_core_id() == 0) maybe_stop_preempt();
                if (status) *status = sig_flag ? sig_flag : ((rc & 0xFF) << 8);
                return spid;
            }
            if (st == SMP_TASK_READY || st == SMP_TASK_RUNNING) {
                found_active = 1;
            }
        }
        res_unlock();
        if (!found_active) {
            if (hw_core_id() == 0) maybe_stop_preempt();
            return -10; /* -ECHILD */
        }
        if (options & WNOHANG) return 0;
        if (hw_core_id() != 0) {
            if (smp_check_killed()) return -4;
            int w;
            for (w = 0; w < 64; w++) {}
        } else if (g_preempt_active) {
            if (proc_get_sig_pend(g_cur_pid) & ~proc_get_sig_mask(g_cur_pid)) return -4;
            proc_block_on(WCHAN_WAIT);
        }
    }
}

static void ksys_deliver_signals(void) {
    if (!g_preempt_active) return;
    int pid = g_cur_pid;
    int ts = cur_task_slot();
    if (g_in_sig_deliver[ts]) return;
    for (;;) {
        int irq = kirq_save();
        int pend = proc_get_sig_pend(pid);
        int mask = proc_get_sig_mask(pid);
        int act  = pend & ~mask;
        if (act == 0) { kirq_restore(irq); return; }
        int sig = -1, s;
        for (s = 1; s < KSIG_NSIG; s++) {
            if (act & (1 << s)) { sig = s; break; }
        }
        if (sig < 0) { kirq_restore(irq); return; }
        proc_set_sig_pend(pid, pend & ~(1 << sig));
        int h = g_sig_handlers[ts * KSIG_NSIG + sig];
        if (h == KSIG_IGN && sig != KSIG_KILL && sig != KSIG_STOP) {
            kirq_restore(irq);
            continue;
        }
        if (h != KSIG_DFL && h != KSIG_IGN && sig != KSIG_KILL && sig != KSIG_STOP) {
            g_in_sig_deliver[ts] = 1;
            kirq_restore(irq);
            void (*fn)(int) = (void (*)(int))h;
            fn(sig);
            g_in_sig_deliver[ts] = 0;
            continue;
        }
        /* Default fatal / stop action */
        if (sig == KSIG_CHLD || sig == KSIG_CONT) {
            kirq_restore(irq);
            continue;
        }
        if (sig == KSIG_STOP) {
            proc_set_exit_sig(pid, sig);
            proc_set_state(pid, PROC_STOPPED);
            proc_wake_chan(WCHAN_WAIT);
            kirq_restore(irq);
            proc_yield();
            continue;
        }
        reap_record_status(pid, sig & 0x7F);
        proc_set_state(pid, PROC_FREE);
        ksys_on_preempt_exit(pid);
        kirq_restore(irq);
        maybe_stop_preempt();
        ksys_do_exit(128 + sig);
        return;
    }
}

static int ksys_kill(int pid, int sig) {
    if (pid <= 0 || sig < 0 || sig >= KSIG_NSIG) return -3; /* -ESRCH */
    int i;
    /* Check Core 0 preemptive PCBs (PIDs < 2048) */
    int maxp = proc_max();
    if (hw_core_id() == 0 && pid < 2048 && pid < maxp) {
        int irq = kirq_save();
        int st_p = proc_get_state(pid);
        if (st_p != PROC_FREE) {
            if (sig == 0) { kirq_restore(irq); return 0; }
            int bit = 1 << sig;
            int ts = pid_to_task_slot(pid);
            if (sig == KSIG_STOP) {
                proc_set_exit_sig(pid, KSIG_STOP);
                proc_set_state(pid, PROC_STOPPED);
                proc_wake_chan(WCHAN_WAIT);
                kirq_restore(irq);
                if (pid == g_cur_pid) proc_yield();
                return 0;
            }
            if (sig == KSIG_CONT) {
                if (st_p == PROC_STOPPED) proc_set_state(pid, PROC_RUNNABLE);
                kirq_restore(irq);
                return 0;
            }
            if (sig == KSIG_KILL) {
                reap_record_status(pid, KSIG_KILL & 0x7F);
                proc_set_state(pid, PROC_FREE);
                ksys_on_preempt_exit(pid);
                kirq_restore(irq);
                maybe_stop_preempt();
                if (pid == g_cur_pid) ksys_do_exit(128 + KSIG_KILL);
                return 0;
            }
            /* Ignored signal? */
            if (g_sig_handlers[ts * KSIG_NSIG + sig] == KSIG_IGN || (proc_get_sig_ign(pid) & bit)) {
                kirq_restore(irq);
                return 0;
            }
            /* Custom handler installed? Queue pending and wake sleeping/blocked target */
            if (g_sig_handlers[ts * KSIG_NSIG + sig] != KSIG_DFL) {
                proc_set_sig_pend(pid, proc_get_sig_pend(pid) | bit);
                if (st_p == PROC_SLEEPING || st_p == PROC_BLOCKED) {
                    proc_set_state(pid, PROC_RUNNABLE);
                    proc_set_wchan(pid, 0);
                }
                kirq_restore(irq);
                return 0;
            }
            /* Default action: ignore SIGCHLD, else terminate */
            if (sig == KSIG_CHLD) { kirq_restore(irq); return 0; }
            reap_record_status(pid, sig & 0x7F);
            proc_set_state(pid, PROC_FREE);
            ksys_on_preempt_exit(pid);
            kirq_restore(irq);
            maybe_stop_preempt();
            if (pid == g_cur_pid) ksys_do_exit(128 + sig);
            return 0;
        }
        kirq_restore(irq);
    }
    if (hw_core_id() != 0 && sig == 0 && pid < 2048 && g_hw.shram_words >= 0x140000) {
        int irq = kirq_save();
        klock_acquire(KLOCK_SYS);
        for (i = 0; i < MEX2_MAX_SLOTS; i++) {
            if (mex2_pid_get(i) != 0 && mex2_own_get(i) == pid) {
                klock_release(KLOCK_SYS);
                kirq_restore(irq);
                return 0;
            }
        }
        klock_release(KLOCK_SYS);
        kirq_restore(irq);
    }
    /* Check SMP run queue */
    for (i = 0; i < SMP_RQ_SLOTS; i++) {
        int base = SMP_RQ_BASE + i * 16;
        int st = peek(base + 0);
        if (st == SMP_TASK_FREE) continue;
        if (peek(base + 1) == pid) {
            if (sig == 0) return (st == SMP_TASK_READY || st == SMP_TASK_RUNNING) ? 0 : -3;
            if (st == SMP_TASK_READY) {
                res_lock();
                if (peek(base + 0) == SMP_TASK_READY) {
                    poke(base + 10, peek(base + 10) | ((sig & 0x7F) << 16));
                    poke(base + 6, 128 + sig);
                    poke(base + 0, SMP_TASK_DONE);
                    int kind = peek(base + 2);
                    int arg1 = peek(base + 5);
                    res_unlock();
                    if (kind == SMP_KIND_MEX2) {
                        int mslot = arg1 & 0xFFFF;
                        int cidx = (arg1 >> 16) & 0xFFFF;
                        if (cidx != 0xFFFF) smp_ctx_release_fds(cidx);
                        mexe_free_slot(mslot);
                    }
                    wake_chan_any(WCHAN_WAIT);
                    return 0;
                }
                res_unlock();
                st = peek(base + 0);
            }
            if (st == SMP_TASK_RUNNING) {
                poke(base + 10, peek(base + 10) | ((sig & 0x7F) << 16));
                return 0;
            }
            return -1;
        }
    }
    return -3;
}

static int ksys_proc_info(int idx, procinfo_t *out) {
    if (!out || idx < 0) return -1;
    int seen = 0, i;
    /* 1. init (PID 0) */
    if (seen == idx) {
        out->pid = 0;
        out->core = 0;
        out->state = 2; /* RUN */
        out->rc = 0;
        strncpy(out->name, "init", 16);
        out->prio = proc_get_prio(0);
        out->res = 0;
        out->ticks = proc_get_ticks(0);
        return 0;
    }
    seen++;
    /* 2. Active non-owned (nested Core 0) MEX2 slots */
    for (i = 0; i < MEX2_MAX_SLOTS; i++) {
        int mpid = mex2_pid_get(i);
        if (mpid > 0 && mex2_own_get(i) == 0 && !(i == 0 && peek(C0REQ_BASE + 8))) {
            if (seen == idx) {
                out->pid = mpid;
                out->core = 0;
                out->state = 2;
                out->rc = 0;
                strncpy(out->name, mex2_name_ptr(i), 16);
                out->prio = 1;
                out->res = 0;
                out->ticks = hw_cycles() >> 10;
                return 0;
            }
            seen++;
        }
    }
    /* 3. Preemptive PCBs */
    int max_p = g_proc_high_pid;
    if (max_p >= proc_max()) max_p = proc_max() - 1;
    for (i = 1; i <= max_p; i++) {
        int st_p = proc_get_state(i);
        if (st_p == PROC_FREE) continue;
        char pname[16];
        proc_get_name(i, pname);
        if (pname[0] != 0) {
            if (seen == idx) {
                out->pid = i;
                out->core = 0;
                if (st_p == PROC_RUNNABLE)      out->state = (i == g_cur_pid) ? 2 : 1;
                else if (st_p == PROC_SLEEPING) out->state = 4;
                else if (st_p == PROC_STOPPED)  out->state = 5;
                else if (st_p == PROC_BLOCKED)  out->state = 6;
                else                            out->state = 3;
                out->rc = 0;
                strncpy(out->name, pname, 16);
                out->prio = proc_get_prio(i);
                out->res = 0;
                out->ticks = proc_get_ticks(i);
                return 0;
            }
            seen++;
        }
    }
    /* 4. SMP run queue */
    for (i = 0; i < SMP_RQ_SLOTS; i++) {
        int base = SMP_RQ_BASE + i * 16;
        int st = peek(base + 0);
        if (st == SMP_TASK_FREE) continue;
        if (seen == idx) {
            int pr_res = peek(base + 9);
            out->pid = peek(base + 1);
            out->core = peek(base + 7);
            out->state = st;
            out->rc = peek(base + 6);
            if (peek(base + 2) == SMP_KIND_MEX2) {
                int ms = peek(base + 5) & 0xFFFF;
                char *nm = (ms >= 0 && ms < MEX2_MAX_SLOTS) ? mex2_name_ptr(ms) : (char *)0;
                if (nm && nm[0]) {
                    strncpy(out->name, nm, 16);
                } else {
                    int k;
                    for (k = 0; k < 5; k++) out->name[k] = peek(base + 11 + k);
                    out->name[5] = 0;
                }
            } else {
                int k;
                for (k = 0; k < 5; k++) out->name[k] = peek(base + 11 + k);
                out->name[5] = 0;
            }
            out->prio = pr_res & 3;
            out->res = (pr_res >> 4) & 255;
            out->ticks = peek(base + 8);
            return 0;
        }
        seen++;
    }
    return -1;
}

/* Init's RPC mailbox uses 0x20000..0x207FF: PID 0 keeps its boot stack,
 * so its reserved SHRAM stack is unused. This is reachable through the pinned
 * SHRAM window on both architectures (unlike high VMM banks on MAYN32).
 * C0REQ+8 holds its address; C0REQ+9 is the shutdown latch. The single mailbox
 * has a ticket and lease so a killed client cannot wedge future requests.
 * Service groups follow both PCB and SMP children independently of PPID;
 * orphaning a child therefore cannot escape service stop/restart. */
#define SVC_META 5 /* state, ticket, owner PID, last activity, next ticket */

static int ksys_service(int op, int a1, int a2) {
    int caller = hw_core_id() ? smp_cur_pid() : g_cur_pid;
    int is_init = hw_core_id() == 0 && caller == 0;
    if (g_hw.shram_words < 0x140000) return -38;
    if (op == SVC_REGISTER) {
        if (!is_init) return -1;
        if (peek(C0REQ_BASE + 8)) return 0;
        int base = SHRAM_BASE + 0x20000;
        memset((void *)base, 0, SVC_META + sizeof(svc_message_t));
        poke(C0REQ_BASE + 9, 0);
        poke(SMP_SERVICE_STOPPING, 0);
        poke(C0REQ_BASE + 8, base);
        return 0;
    }
    if (op == SVC_SHUTTING_DOWN) return is_init ? peek(C0REQ_BASE + 9) : -1;
    if (op == SVC_GROUP_COUNT || op == SVC_GROUP_SIGNAL || op == SVC_GROUP_PRIORITY) {
        if (!is_init || a1 < 1 || a1 > SVC_MAX) return -1;
        if (op == SVC_GROUP_PRIORITY && (a2 < PRIO_HIGH || a2 > PRIO_LOW)) return -22;
        int i, n = 0, irq = kirq_save();
        if (op == SVC_GROUP_SIGNAL && (a2 == KSIG_TERM || a2 == KSIG_KILL)) {
            res_lock();
            poke(SMP_SERVICE_STOPPING, peek(SMP_SERVICE_STOPPING) | (1 << (a1 - 1)));
            res_unlock();
        }
        for (i = 1; i <= g_proc_high_pid; i++) {
            if (proc_get_state(i) != PROC_FREE && g_task_service[pid_to_task_slot(i)] == a1) {
                n++;
                if (op == SVC_GROUP_SIGNAL) ksys_kill(i, a2);
                if (op == SVC_GROUP_PRIORITY) proc_set_prio(i, a2);
            }
        }
        /* SMP membership is stored in the queue, so it survives reparenting
         * and is visible even before the child enters its private kernel. */
        for (i = 0; i < SMP_RQ_SLOTS; i++) {
            int qb = SMP_RQ_BASE + i * 16, pid = 0;
            res_lock();
            int state = peek(qb), meta = peek(qb + 9);
            if ((state == SMP_TASK_READY || state == SMP_TASK_RUNNING) &&
                ((meta >> SMP_RQ_SERVICE_SHIFT) & 255) == a1) {
                n++; pid = peek(qb + 1);
                if (op == SVC_GROUP_PRIORITY) poke(qb + 9, (meta & ~3) | a2);
            }
            res_unlock();
            if (pid && op == SVC_GROUP_SIGNAL) ksys_kill(pid, a2);
        }
        kirq_restore(irq);
        return n;
    }
    int base = peek(C0REQ_BASE + 8);
    if (!base) return -38;
    if (g_task_uid[cur_task_slot()] != 0) return -1;
    svc_message_t *msg = (svc_message_t *)a1;
    int irq = kirq_save();
    klock_acquire(KLOCK_SYS);
    int state = peek(base), ticket = peek(base + 1), result = -22;
    int now = hw_cycles();
    /* Core cycle counters have different boot epochs. Only init's Core 0
     * clock may timestamp and expire a lease. */
    if (is_init && state >= 2 && ((now - peek(base + 3)) & 0x3FFFFFFF) >= SVC_RPC_TIMEOUT) {
        state = 0;
        poke(base, 0);
    }
    int copy_out = 0, copy_in = 0;
    if (op == SVC_SUBMIT && msg) {
        result = -16;
        if (peek(C0REQ_BASE + 9)) result = -108;
        else if (!state) {
            ticket = (peek(base + 4) + 1) & 0x3FFFFFFF;
            if (!ticket) ticket = 1;
            poke(base + 4, ticket);
            poke(base + 1, ticket);
            poke(base + 2, caller);
            poke(base, 1);
            copy_in = 1;
            result = ticket;
        }
    } else if (op == SVC_TAKE && is_init && msg) {
        result = 0;
        if (state == 1) { poke(base + 3, now); poke(base, 2); copy_out = 1; result = ticket; }
    } else if (op == SVC_REPLY && is_init && msg && state == 2 && a2 == ticket) {
        poke(base + 3, now);
        poke(base, 3); copy_in = 1; result = 0;
    } else if (op == SVC_RESULT || op == SVC_CANCEL) {
        result = -2;
        if (state && a2 == ticket && peek(base + 2) == caller) {
            result = -11;
            if (op == SVC_CANCEL || (state == 3 && msg)) {
                poke(base, 0); result = 0;
                copy_out = op == SVC_RESULT;
            }
        }
    }
    if (copy_out) memcpy(msg, (void *)(base + SVC_META), sizeof(svc_message_t));
    if (copy_in) {
        memcpy((void *)(base + SVC_META), msg, sizeof(svc_message_t));
        svc_message_t *dst = (svc_message_t *)(base + SVC_META);
        dst->name[SVC_NAME - 1] = 0;
        dst->text[SVC_TEXT - 1] = 0;
    }
    klock_release(KLOCK_SYS);
    kirq_restore(irq);
    return result;
}

int ksys_sh_exec(const char *cmd) {
    if (!cmd) return 0;
    int d = stage_alloc();
    if (d < 0) return 127;
    char **ptrs = stage_ptrs(d);
    char *pool = stage_pool(d);
    int ppos = 0;
    char *c0 = pool + ppos;
    const char *sh_p = "/bin/sh";
    int k = 0;
    while (sh_p[k]) pool[ppos++] = sh_p[k++];
    pool[ppos++] = 0;
    char *c1 = pool + ppos;
    pool[ppos++] = '-'; pool[ppos++] = 'c'; pool[ppos++] = 0;
    char *c2 = pool + ppos;
    k = 0;
    while (cmd[k] && ppos < STAGE_POOL_MAX - 2) pool[ppos++] = cmd[k++];
    pool[ppos++] = 0;
    ptrs[0] = c0; ptrs[1] = c1; ptrs[2] = c2; ptrs[3] = (char *)0;
    int irq = kirq_save();
    klock_acquire(KLOCK_MFS);
    int ino = mfs_resolve(0, "/bin/sh");
    int ok = (ino > 0 && g_inodes[ino].type == FT_BIN);
    klock_release(KLOCK_MFS);
    kirq_restore(irq);
    if (!ok) { stage_free(d); return 127; }
    int rc = 0;
    int er = mexe_exec_argv(ino, 3, ptrs, &rc);
    stage_free(d);
    if (er < 0) return 127;
    return rc;
}

static int dma_bank_allowed(int bank, int owner) {
    int actual = vmm_bank_owner_get(bank);
    return vmm_bank_sh_off(bank) >= 0 && (actual == owner || actual == VMM_OWNER_SHM);
}

int ksys_dispatch(int num, int a0, int a1, int a2) {
    if (num == SYS_SERVICE) return ksys_service(a0, a1, a2);
    if (num == SYS_DEBUG) return kdebug_control(a0, a1, a2);
    /* The foreground debug transport owns this core's interrupt vector. */
    if (g_debug_active && (num == SYS_THREAD ||
        (num == SYS_SPAWN && (a2 & SPAWN_PREEMPT)))) return -16;
    int _ret = -1;
    if (num == SYS_EXIT)       { ksys_do_exit(a0); return a0; }
    /* Hot path syscalls dispatched first */
    if (num == SYS_GFX) {
        if (a0 >= 11 && a0 <= 13 && !g_hw.has_ps2) return a0 == 11 ? 0 : (6 << 24);
        if (!(a0 >= 11 && a0 <= 13) && !g_hw.has_fb) return -19;
        if (a0 == 13) {
            for (;;) {
                int on_ap = hw_core_id() != 0;
                if (on_ap && (peek(SMP_SHUTDOWN) != 0 || smp_check_killed())) return (6 << 24);
                int q = kirq_save();
                klock_acquire(KLOCK_GFX);
                int ev = (drv_ps2_count() > 0) ? drv_ps2_pop() : 0;
                klock_release(KLOCK_GFX);
                kirq_restore(q);
                if (ev != 0) return ev;
                /* The hardware WAIT register stalls the entire core. Sleep a
                 * schedulable task instead, without holding the graphics lock. */
                if (!on_ap) {
                    if (g_preempt_active) proc_sleep_cyc(4000);
                    ksys_deliver_signals();
                }
            }
        }
        if (hw_core_id() != 0 && (a0 == 11 || a0 == 12) &&
            (peek(SMP_SHUTDOWN) != 0 || smp_check_killed())) {
            return (a0 == 11) ? 1 : (6 << 24);
        }
        int q = kirq_save();
        klock_acquire(KLOCK_GFX);
        int r = 0;
        if (a0 == 14)      drv_fb_batch((const int *)a1, a2);
        else if (a0 == 0)  drv_fb_clear(a1);
        else if (a0 == 1)  drv_fb_present();
        else if (a0 == 2)  r = drv_fb_width();
        else if (a0 == 3)  r = drv_fb_height();
        else if (a0 == 4)  drv_fb_set_mode(a1, a2);
        else if (a0 == 5)  { g_gfx_x = a1; g_gfx_y = a2; }
        else if (a0 == 6)  drv_fb_rect(g_gfx_x, g_gfx_y, (a1 >> 16) & 0xFFFF, a1 & 0xFFFF, a2);
        else if (a0 == 7)  drv_fb_box(g_gfx_x, g_gfx_y, (a1 >> 16) & 0xFFFF, a1 & 0xFFFF, a2);
        else if (a0 == 8)  drv_fb_text(g_gfx_x, g_gfx_y, (const char *)a1, a2, g_gfx_bg);
        else if (a0 == 9)  g_gfx_bg = a1;
        else if (a0 == 10) drv_fb_char(g_gfx_x, g_gfx_y, a1, a2, g_gfx_bg);
        else if (a0 == 11) r = drv_ps2_count();
        else if (a0 == 12) r = drv_ps2_pop();
        else r = -1;
        klock_release(KLOCK_GFX);
        kirq_restore(q);
        return r;
    }
    if (num == SYS_TICKS)      { return hw_cycles(); }
    if (num == SYS_KSTAT) {
        if (a0 == KSTAT_CORE_INFO) {
            int *out = (int *)a2;
            if (!out) return -1;
            out[0] = smp_core_state(a1);
            out[1] = smp_core_jobs(a1);
            return 0;
        }
        if (a0 == KSTAT_MEM_INFO) {
            meminfo_t *mi = (meminfo_t *)a1;
            if (!mi) return -1;
            int k;
            for (k = 0; k < VMM_NUM_WINS; k++) {
                mi->win_tile[k]   = g_win_tile[k];
                mi->win_off[k]    = g_win_off[k];
                mi->win_pinned[k] = g_win_pinned[k];
            }
            mi->num_banks  = VMM_NUM_BANKS;
            mi->bank_words = vmm_bank_words();
            for (k = 0; k < VMM_NUM_BANKS && k < 64; k++) mi->bank_owner[k] = vmm_bank_owner_get(k);
            for (; k < 64; k++) mi->bank_owner[k] = 0;
            return 0;
        }
        if (a0 == KSTAT_PREEMPT_ACTIVE) return (g_preempt_active || hw_core_id() != 0 || smp_count_preempt_active() > 0) ? 1 : 0;
        if (a0 == KSTAT_IRQ_MASK)       { proc_irq_mask(); klock_acquire(KLOCK_WM); return 0; }
        if (a0 == KSTAT_IRQ_UNMASK)     { klock_release(KLOCK_WM); proc_irq_unmask(); return 0; }
        return -1;
    }
    if (num == SYS_YIELD) {
        if (hw_core_id() != 0) {
            int ks = smp_check_killed();
            if (ks) ksys_do_exit(128 + ks);
            int w;
            for (w = 0; w < 64; w++) {}
            return 0;
        }
        proc_yield();
        ksys_deliver_signals();
        return 0;
    }
    if (num == SYS_SLEEP) {
        if (hw_core_id() != 0) {
            int wake = hw_cycles() + a0;
            while (hw_cycles() < wake) {
                if (peek(SMP_SHUTDOWN) != 0) return 0;
                int ks = smp_check_killed();
                if (ks) ksys_do_exit(128 + ks);
            }
            return 0;
        }
        proc_sleep_cyc(a0);
        ksys_deliver_signals();
        return 0;
    }
    if (num == SYS_SDIV)       { return drv_sdiv(a0, a1); }
    if (num == SYS_SMOD)       { return drv_smod(a0, a1); }
    if (num == SYS_READ)       { _ret = ksys_read_fd(a0, (char *)a1, a2); ksys_deliver_signals(); return _ret; }
    if (num == SYS_WRITE)      { _ret = ksys_write_fd(a0, (const char *)a1, a2); ksys_deliver_signals(); return _ret; }
    if (num == SYS_PUTC)       { k_putc(a0); return 0; }
    if (num == SYS_PUTINT)     { k_putint(a0); return 0; }
    if (num == SYS_PUTS)       { k_puts((char *)a0); return 0; }
    if (num == SYS_GETC)       { return k_getc_in(); }
    if (num == SYS_OPEN)       { int q = kirq_save(); int r = ksys_open((const char *)a0, a1); kirq_restore(q); return r; }
    if (num == SYS_CLOSE)      { int q = kirq_save(); klock_acquire(KLOCK_SYS); int r = ksys_close(a0); klock_release(KLOCK_SYS); kirq_restore(q); return r; }
    if (num == SYS_DUP)        { int q = kirq_save(); klock_acquire(KLOCK_SYS); int r = ksys_dup(a0); klock_release(KLOCK_SYS); kirq_restore(q); return r; }
    if (num == SYS_DUP2)       { int q = kirq_save(); klock_acquire(KLOCK_SYS); int r = ksys_dup2(a0, a1); klock_release(KLOCK_SYS); kirq_restore(q); return r; }
    if (num == SYS_PIPE)       { int q = kirq_save(); klock_acquire(KLOCK_SYS); int r = ksys_pipe((int *)a0); klock_release(KLOCK_SYS); kirq_restore(q); return r; }
    if (num == SYS_PTY)        { int q = kirq_save(); klock_acquire(KLOCK_SYS); int r = ksys_pty(a0, a1, a2); klock_release(KLOCK_SYS); kirq_restore(q); return r; }
    if (num == SYS_UNLINK)     { int q = kirq_save(); klock_acquire(KLOCK_MFS); int r = mfs_unlink(cur_cwd(), (const char *)a0); klock_release(KLOCK_MFS); kirq_restore(q); return r; }
    if (num == SYS_MKDIR)      { int q = kirq_save(); klock_acquire(KLOCK_MFS); int r = mfs_mkdir(cur_cwd(), (const char *)a0); klock_release(KLOCK_MFS); kirq_restore(q); return r; }
    if (num == SYS_SYMLINK)    { int q = kirq_save(); klock_acquire(KLOCK_MFS); int r = mfs_symlink(cur_cwd(), (const char *)a0, (const char *)a1); klock_release(KLOCK_MFS); kirq_restore(q); return (r >= 0) ? 0 : -1; }
    if (num == SYS_READLINK)   { int q = kirq_save(); klock_acquire(KLOCK_MFS); int r = mfs_readlink(cur_cwd(), (const char *)a0, (char *)a1, a2); klock_release(KLOCK_MFS); kirq_restore(q); return r; }
    if (num == SYS_LSTAT)      { int q = kirq_save(); klock_acquire(KLOCK_MFS); int r = ksys_lstat((const char *)a0, (mstat_t *)a1); klock_release(KLOCK_MFS); kirq_restore(q); return r; }
    if (num == SYS_CHMOD)      { int q = kirq_save(); klock_acquire(KLOCK_MFS); int r = mfs_chmod(cur_cwd(), (const char *)a0, a1); klock_release(KLOCK_MFS); kirq_restore(q); return r; }
    if (num == SYS_CHOWN)      { int q = kirq_save(); klock_acquire(KLOCK_MFS); int r = mfs_chown(cur_cwd(), (const char *)a0, a1, a2); klock_release(KLOCK_MFS); kirq_restore(q); return r; }
    if (num == SYS_FTRUNCATE)  {
        int q = kirq_save();
        int ts = cur_task_slot();
        if (a0 < 0 || a0 >= MAX_FDS) { kirq_restore(q); return -9; }
        int idx = fd_idx(ts, a0);
        if (g_fd_type[idx] != FD_FILE) { kirq_restore(q); return -22; }
        klock_acquire(KLOCK_MFS);
        int r = mfs_truncate_len(g_fd_ino[idx], a1);
        klock_release(KLOCK_MFS);
        kirq_restore(q);
        return r;
    }
    if (num == SYS_MKFIFO)     {
        int q = kirq_save();
        klock_acquire(KLOCK_MFS);
        int r = mfs_create(cur_cwd(), (const char *)a0, FT_FIFO);
        klock_release(KLOCK_MFS);
        kirq_restore(q);
        return (r >= 0) ? 0 : -1;
    }
    if (num == SYS_FSCTL)      {
        int q = kirq_save();
        klock_acquire(KLOCK_MFS);
        int r = -22;
        if (a0 == FSCTL_FSCK_CHECK)       r = mfs_fsck(0, (fsck_info_t *)a1);
        else if (a0 == FSCTL_FSCK_REPAIR) r = mfs_fsck(1, (fsck_info_t *)a1);
        else if (a0 == FSCTL_STAT_CACHE)  r = mfs_is_dirty() ? 1 : 0;
        klock_release(KLOCK_MFS);
        kirq_restore(q);
        return r;
    }
    if (num == SYS_SIGNAL)     {
        if (a0 <= 0 || a0 >= KSIG_NSIG || a0 == KSIG_KILL || a0 == KSIG_STOP) return -22;
        int q = kirq_save();
        int ts = cur_task_slot();
        int old = g_sig_handlers[ts * KSIG_NSIG + a0];
        g_sig_handlers[ts * KSIG_NSIG + a0] = a1;
        int ign = proc_get_sig_ign(g_cur_pid);
        if (a1 == KSIG_IGN) proc_set_sig_ign(g_cur_pid, ign | (1 << a0));
        else                proc_set_sig_ign(g_cur_pid, ign & ~(1 << a0));
        kirq_restore(q);
        return old;
    }
    if (num == SYS_SIGMASK)    {
        int q = kirq_save();
        int old = proc_get_sig_mask(g_cur_pid);
        int forbid = (1 << KSIG_KILL) | (1 << KSIG_STOP);
        int nm = old;
        if (a0 == SIG_BLOCK)        nm = old | a1;
        else if (a0 == SIG_UNBLOCK) nm = old & ~a1;
        else if (a0 == SIG_SETMASK) nm = a1;
        proc_set_sig_mask(g_cur_pid, nm & ~forbid);
        kirq_restore(q);
        ksys_deliver_signals();
        return old;
    }
    if (num == SYS_NICE)       {
        int q = kirq_save();
        int tpid = (a0 <= 0) ? g_cur_pid : a0;
        if (tpid < 0 || tpid >= proc_max() || proc_get_state(tpid) == PROC_FREE) { kirq_restore(q); return -3; }
        proc_set_prio(tpid, a1);
        kirq_restore(q);
        return 0;
    }
    if (num == SYS_SHM)        { int q = kirq_save(); int r = ksys_shm(a0, a1, a2); kirq_restore(q); return r; }
    if (num == SYS_GETUID)     { return g_task_uid[cur_task_slot()]; }
    if (num == SYS_SETUID)     {
        int ts = cur_task_slot();
        if (g_task_uid[ts] != 0 && a0 != g_task_uid[ts]) return -1;
        g_task_uid[ts] = a0;
        return 0;
    }
    if (num == SYS_GETGID)     { return g_task_gid[cur_task_slot()]; }
    if (num == SYS_SETGID)     {
        int ts = cur_task_slot();
        if (g_task_uid[ts] != 0 && a0 != g_task_gid[ts]) return -1;
        g_task_gid[ts] = a0;
        return 0;
    }
    if (num == SYS_CHDIR)      {
        int q = kirq_save();
        klock_acquire(KLOCK_MFS);
        int ino = mfs_resolve(cur_cwd(), (const char *)a0);
        int ok = (ino >= 0 && g_inodes[ino].type == FT_DIR);
        klock_release(KLOCK_MFS);
        if (!ok) { kirq_restore(q); return -1; }
        set_cur_cwd(ino);
        kirq_restore(q);
        return 0;
    }
    if (num == SYS_RENAME)     { int q = kirq_save(); klock_acquire(KLOCK_MFS); int r = mfs_rename(cur_cwd(), (const char *)a0, (const char *)a1); klock_release(KLOCK_MFS); kirq_restore(q); return r; }
    if (num == SYS_STAT)       { int q = kirq_save(); klock_acquire(KLOCK_MFS); int r = ksys_stat((const char *)a0, (mstat_t *)a1); klock_release(KLOCK_MFS); kirq_restore(q); return r; }
    if (num == SYS_READDIR)    { int q = kirq_save(); klock_acquire(KLOCK_MFS); int r = ksys_readdir((const char *)a0, a1, (char *)a2); klock_release(KLOCK_MFS); kirq_restore(q); return r; }
    if (num == SYS_GETCWD)     { int q = kirq_save(); klock_acquire(KLOCK_MFS); mfs_pwd_str(cur_cwd(), (char *)a0); klock_release(KLOCK_MFS); kirq_restore(q); return 0; }
    if (num == SYS_ARGC)       { return g_task_argc[cur_task_slot()]; }
    if (num == SYS_ARGV)       {
        int ts = cur_task_slot();
        int ac = g_task_argc[ts];
        char **av = g_task_argv[ts];
        return (av && a0 >= 0 && a0 < ac) ? (int)av[a0] : 0;
    }
    if (num == SYS_GETPID)     { return (hw_core_id() != 0) ? smp_cur_pid() : g_cur_pid; }
    if (num == SYS_SYNC)       { int q = kirq_save(); klock_acquire(KLOCK_MFS); int r = mfs_sync(); klock_release(KLOCK_MFS); kirq_restore(q); return r; }
    if (num == SYS_BANK_ALLOC) { int q = kirq_save(); int r = vmm_bank_alloc(((hw_core_id() != 0) ? smp_cur_pid() : g_cur_pid) + 1); kirq_restore(q); return r; }
    if (num == SYS_BANK_FREE)  { int q = kirq_save(); int r = vmm_bank_free_owned(a0, ((hw_core_id() != 0) ? smp_cur_pid() : g_cur_pid) + 1); kirq_restore(q); return r; }
    if (num == SYS_BANK_MAP)   { int q = kirq_save(); int r = vmm_map_user_bank_owned(a0, a1, ((hw_core_id() != 0) ? smp_cur_pid() : g_cur_pid) + 1); kirq_restore(q); return r; }
    if (num == SYS_SYSINFO) {
        hwinfo_t *dst = (hwinfo_t *)a0;
        if (!dst) return -1;
        memcpy(dst, &g_hw, sizeof(hwinfo_t));
        dst->mfs_total_blks = g_mfs_total_blks;
        dst->mfs_used_blks  = mfs_used_blks_get();
        dst->busy_divs      = res_count_busy(R_KIND_DIV);
        dst->busy_fpus      = res_count_busy(R_KIND_FPU);
        dst->busy_xalus     = res_count_busy(R_KIND_XALU);
        dst->busy_dmas      = res_count_busy(R_KIND_DMA);
        dst->busy_bitops    = res_count_busy(R_KIND_BITOP);
        dst->boot_stage     = g_boot_stage;
        dst->boot_mfs_lba   = g_boot_mfs_lba;
        dst->boot_cycles    = g_boot_cycles;
        dst->mfs_disk_mode  = g_mfs_disk_mode;
        int ui = 0, k;
        for (k = 0; k < MFS_MAX_INODES; k++) if (g_inodes[k].used) ui++;
        dst->mfs_used_inodes = ui;
        dst->mfs_max_inodes  = MFS_MAX_INODES;
        int fb = 0;
        for (k = VMM_USER_FIRST; k < VMM_NUM_BANKS; k++) if (vmm_bank_owner_get(k) == 0) fb++;
        dst->user_banks_free  = fb;
        dst->user_banks_total = VMM_NUM_BANKS - VMM_USER_FIRST;
        dst->user_bank_words  = vmm_bank_words();
        return 0;
    }
    if (num == SYS_LSEEK) {
        int q = kirq_save();
        int ts = cur_task_slot();
        int fd = a0, off = a1, whence = a2;
        if (fd < 0 || fd >= MAX_FDS) { kirq_restore(q); return -1; }
        int idx = fd_idx(ts, fd);
        if (g_fd_type[idx] != FD_FILE) { kirq_restore(q); return -1; }
        int ino = g_fd_ino[idx];
        klock_acquire(KLOCK_MFS);
        int isz = g_inodes[ino].size;
        klock_release(KLOCK_MFS);
        int npos = g_fd_pos[idx];
        if (whence == SEEK_SET) npos = off;
        else if (whence == SEEK_CUR) npos += off;
        else if (whence == SEEK_END) npos = isz + off;
        if (npos < 0) npos = 0;
        g_fd_pos[idx] = npos;
        kirq_restore(q);
        return npos;
    }
    if (num == SYS_RES_REQ) { int q = kirq_save(); int r = res_acquire(a0, a1, ((hw_core_id() != 0) ? smp_cur_pid() : g_cur_pid) + 1); kirq_restore(q); return r; }
    if (num == SYS_RES_REL) { int q = kirq_save(); int r = res_release(a0, ((hw_core_id() != 0) ? smp_cur_pid() : g_cur_pid) + 1); kirq_restore(q); return r; }
    if (num == SYS_RES_LIST) {
        hw_resource_t *dst = (hw_resource_t *)a0;
        int i, n = a1;
        if (n < 0 || (n > 0 && !dst)) return -1;
        if (n > g_hw_resource_count) n = g_hw_resource_count;
        for (i = 0; i < n; i++) dst[i] = g_hw_resources[i];
        return g_hw_resource_count;
    }
    if (num == SYS_SH_EXEC) { return ksys_sh_exec((const char *)a0); }
    if (num == SYS_GETENV)  { int q = kirq_save(); int r = (int)kenv_get((const char *)a0); kirq_restore(q); return r; }
    if (num == SYS_SETENV)  { int q = kirq_save(); int r = kenv_set((const char *)a0, (const char *)a1, a2); kirq_restore(q); return r; }
    if (num == SYS_UNSETENV){ int q = kirq_save(); int r = kenv_unset((const char *)a0); kirq_restore(q); return r; }
    if (num == SYS_ENV_AT)  { int q = kirq_save(); int r = kenv_at(a0, (char *)a1, a2); kirq_restore(q); return r; }
    if (num == SYS_SPAWN)   { return ksys_spawn((const char *)a0, (char **)a1, a2); }
    if (num == SYS_WAITPID) { _ret = ksys_waitpid(a0, (int *)a1, a2); ksys_deliver_signals(); return _ret; }
    if (num == SYS_KILL)    { return ksys_kill(a0, a1); }
    if (num == SYS_PROC_INFO){ int q = kirq_save(); int r = ksys_proc_info(a0, (procinfo_t *)a1); kirq_restore(q); return r; }
    if (num == SYS_HALT) {
        if (g_task_uid[cur_task_slot()] != 0) return -1;
        if ((hw_core_id() != 0 || g_cur_pid != 0) &&
            g_hw.shram_words >= 0x140000 && peek(C0REQ_BASE + 8)) {
            poke(C0REQ_BASE + 9, 1);
            return 0;
        }
        smp_shutdown_all(); k_puts("MAYNIX halted.\n"); halt(); return 0;
    }
    if (num == SYS_MOUNT)   { int q = kirq_save(); klock_acquire(KLOCK_MFS); int r = mfs_mount(); klock_release(KLOCK_MFS); kirq_restore(q); return r; }
    if (num == SYS_ISATTY)  {
        if (a0 < 0 || a0 >= MAX_FDS) return 0;
        int t = g_fd_type[fd_idx(cur_task_slot(), a0)];
        return (t == FD_CONSOLE || t == FD_TTY || t == FD_PTY_S) ? 1 : 0;
    }
    if (num == SYS_TTY_CTL) {
        int q = kirq_save();
        int idx = fd_idx(cur_task_slot(), STDIN_FILENO);
        if (g_fd_type[idx] == FD_PTY_S) {
            klock_acquire(KLOCK_SYS);
            int p = g_fd_pipe[idx];
            int r = -1;
            if (a0 == 0) r = (pty_m_get(p, 2) > 0 || pty_m_get(p, 11) ? 1 : 0) | 2;
            else if (a0 == 1) { pty_m_set(p, 8, (a1 != 0) ? 1 : 0); r = 0; }
            else if (a0 == 2) r = ((pty_m_get(p, 10) & 0xFFFF) << 16) | (pty_m_get(p, 9) & 0xFFFF);
            klock_release(KLOCK_SYS);
            kirq_restore(q);
            return r;
        }
        kirq_restore(q);
        if (a0 == 0) return peek(0x32);
        if (a0 == 1) { poke(0x33, a1); return 0; }
        if (a0 == 2) return peek(0x34);
        return -1;
    }
    if (num == SYS_DMA) {
        int dst_bank = (a1 >> 16) & 0xFFFF;
        int words    = a1 & 0xFFFF;
        if (words <= 0 || words > vmm_bank_words()) return -1;
        int q = kirq_save();
        int owner = (hw_core_id() != 0 ? smp_cur_pid() : g_cur_pid) + 1;
        int rc = -1;
        if (dma_bank_allowed(dst_bank, owner)) {
            if (a0 == DMA_OP_BANK_FILL)
                rc = drv_dma_fill(vmm_bank_sh_off(dst_bank), words, a2);
            else if (a0 == DMA_OP_BANK_COPY && dma_bank_allowed(a2, owner))
                rc = drv_dma_bank_copy(a2, dst_bank, words);
        }
        kirq_restore(q);
        return rc;
    }
    if (num == SYS_FPU) {
        if (a0 == FPU_OP_ITOF) return drv_fpu_itof(a1);
        if (a0 == FPU_OP_FTOI) return drv_fpu_ftoi(a1);
        if (a0 == FPU_OP_ADD)  return drv_fpu_add(a1, a2);
        if (a0 == FPU_OP_SUB)  return drv_fpu_sub(a1, a2);
        if (a0 == FPU_OP_MUL)  return drv_fpu_mul(a1, a2);
        if (a0 == FPU_OP_DIV)  return drv_fpu_div(a1, a2);
        return -1;
    }
    if (num == SYS_THREAD) {
        if (a0 == THREAD_OP_SPAWN) {
            return proc_spawn_thread((const char *)a1, a2, cur_task_slot());
        }
        if (a0 == THREAD_OP_RUN) {
            int ta = g_win_tile[USER_WIN_A], oa = g_win_off[USER_WIN_A];
            int tb = g_win_tile[USER_WIN_B], ob = g_win_off[USER_WIN_B];
            int switches = g_sched_switches, irqs = g_sched_irqs;
            proc_run_preempt(a1);
            vmm_map_win(USER_WIN_A, ta, oa);
            vmm_map_win(USER_WIN_B, tb, ob);
            int *st = (int *)a2;
            if (st) { st[0] = g_sched_switches - switches; st[1] = g_sched_irqs - irqs; }
            return 0;
        }
        return -1;
    }
    if (num == SYS_SMP_JOB) {
        if (a0 == SMP_JOB_SPAWN) {
            smp_job_req_t *req = (smp_job_req_t *)a1;
            if (!req) return -1;
            return smp_spawn_user_fn(req->fn_addr, req->arg0, g_win_off[USER_WIN_A],
                                     req->prio, req->res_mask, req->name);
        }
        if (a0 == SMP_JOB_WAIT) {
            int rc = 0, cid = 0;
            int r = smp_wait_slot(a1, &rc, &cid);
            int *out = (int *)a2;
            if (out) { out[0] = rc; out[1] = cid; }
            return r;
        }
        return -1;
    }
    if (num == SYS_GETRANDOM) {
        char *out = (char *)a0;
        int i;
        if (a1 < 0 || a1 > 4096) return -1;
        if (a1 == 0) return 0;
        if (!out) return -1;
        int ri = res_find_class(MAYN_RES_RNG, 0);
        if (ri < 0) return -1;
        int irq = kirq_save();
        klock_acquire(KLOCK_SYS);
        portal_map(3, g_hw_resources[ri].tile, 0);
        int base = portal_addr(3, 0);
        int ok = peek(base) == 0x524E4731;
        for (i = 0; ok && i < a1; i++) {
            if ((peek(base + 1) & 3) != 1) { ok = 0; break; }
            int r = peek(base + 2);
            int j;
            for (j = 0; j < 4 && i < a1; j++) out[i++] = (r >> (8 * j)) & 255;
            i--;
        }
        if (!ok) for (i = 0; i < a1; i++) out[i] = 0;
        klock_release(KLOCK_SYS);
        kirq_restore(irq);
        return ok ? a1 : -1;
    }
    if (num == SYS_NET) {
        int ts = cur_task_slot();
        if (a0 == NET_OP_INFO) return net_get_info((net_info_t *)a1);
        if (a0 == NET_OP_SET_CFG) {
            int *cfg = (int *)a1;
            if (!cfg) return -1;
            return net_set_cfg(cfg[0], cfg[1], cfg[2], cfg[3], cfg[4]);
        }
        if (a0 == NET_OP_ARP_LIST) return net_arp_list((net_arp_entry_t *)a1, a2);
        if (a0 == NET_OP_PING)     return net_ping(a1, a2 & 0xFFFF, (a2 >> 16) & 0xFFFF);
        if (a0 == NET_OP_DNS)      return net_dns_resolve((const char *)a1, (int *)a2);
        if (a0 == NET_OP_POLL)     { net_poll(); return 0; }
        if (a0 == NET_OP_AVAIL) {
            if (a1 < 0 || a1 >= MAX_FDS) return -2;
            int idx = fd_idx(ts, a1);
            if (g_fd_type[idx] != FD_SOCK) return -2;
            return net_sock_avail(g_fd_pipe[idx]);
        }
        if (a0 == NET_OP_CLOEXEC) {
            if (a1 < 0 || a1 >= MAX_FDS) return -1;
            int idx = fd_idx(ts, a1);
            if (g_fd_type[idx] != FD_SOCK) return -1;
            g_fd_flags[idx] |= FD_FLAG_CLOEXEC;
            return 0;
        }
        if (a0 == NET_OP_SOCKET) {
            int fd = fd_alloc_task(ts, 0);
            if (fd < 0) return -1;
            int sid = net_sock_open(a1);
            if (sid < 0) return -1;
            int idx = fd_idx(ts, fd);
            g_fd_type[idx] = FD_SOCK;
            g_fd_pipe[idx] = sid;
            g_fd_ino[idx] = 0;
            g_fd_pos[idx] = 0;
            g_fd_flags[idx] = 0;
            return fd;
        }
        if (a0 == NET_OP_BIND) {
            if (a1 < 0 || a1 >= MAX_FDS) return -1;
            int idx = fd_idx(ts, a1);
            if (g_fd_type[idx] != FD_SOCK) return -1;
            return net_sock_bind(g_fd_pipe[idx], a2);
        }
        if (a0 == NET_OP_LISTEN) {
            if (a1 < 0 || a1 >= MAX_FDS) return -1;
            int idx = fd_idx(ts, a1);
            if (g_fd_type[idx] != FD_SOCK) return -1;
            return net_sock_listen(g_fd_pipe[idx]);
        }
        if (a0 == NET_OP_ACCEPT) {
            net_req_t *rq = (net_req_t *)a1;
            if (!rq || rq->fd < 0 || rq->fd >= MAX_FDS) return -1;
            int idx = fd_idx(ts, rq->fd);
            if (g_fd_type[idx] != FD_SOCK) return -1;
            int nfd = fd_alloc_task(ts, 0);
            if (nfd < 0) return -1;
            int cip = 0, cport = 0;
            int csid = net_sock_accept(g_fd_pipe[idx], &cip, &cport);
            if (csid < 0) return -1;
            int nidx = fd_idx(ts, nfd);
            g_fd_type[nidx] = FD_SOCK;
            g_fd_pipe[nidx] = csid;
            g_fd_ino[nidx] = 0;
            g_fd_pos[nidx] = 0;
            g_fd_flags[nidx] = 0;
            rq->ip = cip;
            rq->port = cport;
            return nfd;
        }
        if (a0 == NET_OP_CONNECT) {
            net_req_t *rq = (net_req_t *)a1;
            if (!rq || rq->fd < 0 || rq->fd >= MAX_FDS) return -1;
            int idx = fd_idx(ts, rq->fd);
            if (g_fd_type[idx] != FD_SOCK) return -1;
            return net_sock_connect(g_fd_pipe[idx], rq->ip, rq->port);
        }
        if (a0 == NET_OP_SENDTO) {
            net_req_t *rq = (net_req_t *)a1;
            if (!rq || rq->fd < 0 || rq->fd >= MAX_FDS) return -1;
            int idx = fd_idx(ts, rq->fd);
            if (g_fd_type[idx] != FD_SOCK) return -1;
            return net_sock_sendto(g_fd_pipe[idx], (const char *)rq->buf, rq->len, rq->ip, rq->port);
        }
        if (a0 == NET_OP_RECVFROM) {
            net_req_t *rq = (net_req_t *)a1;
            if (!rq || rq->fd < 0 || rq->fd >= MAX_FDS) return -1;
            int idx = fd_idx(ts, rq->fd);
            if (g_fd_type[idx] != FD_SOCK) return -1;
            int sip = 0, sport = 0;
            int n = net_sock_recvfrom(g_fd_pipe[idx], (char *)rq->buf, rq->len, &sip, &sport, rq->flags);
            rq->ip = sip;
            rq->port = sport;
            return n;
        }
        if (a0 == NET_OP_CLOSE) {
            return ksys_close_task(ts, a1);
        }
        return -1;
    }
    return -1;
}

/* ============================================================================
 * Kernel Environment Variable Store (SHRAM Bank 0: 0x10B00..0x10FFF, 0 LRAM!)
 *   16 slots * 80 words = 1280 words (key[20] + val[60])
 * ============================================================================ */
#define ENV_MAX_SLOTS  16
#define ENV_SLOT_WORDS 80
#define ENV_KEY_CAP    20
#define ENV_VAL_CAP    60
#define ENV_SHRAM_BASE (SHRAM_BASE + 0x0B00)

static char *kenv_key_ptr(int s) { return (char *)(ENV_SHRAM_BASE + s * ENV_SLOT_WORDS); }
static char *kenv_val_ptr(int s) { return (char *)(ENV_SHRAM_BASE + s * ENV_SLOT_WORDS + ENV_KEY_CAP); }

char *kenv_get(const char *name) {
    if (!name || !name[0]) return (char *)0;
    int s;
    for (s = 0; s < ENV_MAX_SLOTS; s++) {
        char *kp = kenv_key_ptr(s);
        if (kp[0] && strcmp(kp, name) == 0) return kenv_val_ptr(s);
    }
    return (char *)0;
}

int kenv_set(const char *name, const char *val, int overwrite) {
    if (!name || !name[0] || !val) return -1;
    int s, free_s = -1;
    for (s = 0; s < ENV_MAX_SLOTS; s++) {
        char *kp = kenv_key_ptr(s);
        if (kp[0] == 0) { if (free_s < 0) free_s = s; }
        else if (strcmp(kp, name) == 0) {
            if (!overwrite) return 0;
            strncpy(kenv_val_ptr(s), val, ENV_VAL_CAP);
            return 0;
        }
    }
    if (free_s < 0) return -1;
    strncpy(kenv_key_ptr(free_s), name, ENV_KEY_CAP);
    strncpy(kenv_val_ptr(free_s), val, ENV_VAL_CAP);
    return 0;
}

int kenv_unset(const char *name) {
    if (!name || !name[0]) return -1;
    int s;
    for (s = 0; s < ENV_MAX_SLOTS; s++) {
        char *kp = kenv_key_ptr(s);
        if (kp[0] && strcmp(kp, name) == 0) { kp[0] = 0; return 0; }
    }
    return -1;
}

int kenv_at(int idx, char *buf, int cap) {
    if (!buf || cap <= 1 || idx < 0) return -1;
    int s, seen = 0;
    for (s = 0; s < ENV_MAX_SLOTS; s++) {
        char *kp = kenv_key_ptr(s);
        if (kp[0] == 0) continue;
        if (seen == idx) {
            char *vp = kenv_val_ptr(s);
            int p = 0, i = 0;
            while (kp[i] && p < cap - 2) buf[p++] = kp[i++];
            if (p < cap - 1) buf[p++] = '=';
            i = 0;
            while (vp[i] && p < cap - 1) buf[p++] = vp[i++];
            buf[p] = 0;
            return 0;
        }
        seen++;
    }
    return -1;
}

static void kenv_init(void) {
    int s;
    for (s = 0; s < ENV_MAX_SLOTS; s++) kenv_key_ptr(s)[0] = 0;
    kenv_set("PATH", "/bin", 1);
    kenv_set("INCLUDE_DIRS", "/include:/etc", 1);
    kenv_set("HOME", "/", 1);
    kenv_set("SHELL", "/bin/sh", 1);
    kenv_set("USER", "root", 1);
    kenv_set("TERM", "maynix", 1);
}

int  g_mex2_depth;
int  g_mex2_pid[MEX2_MAX_SLOTS];
char g_mex2_name[MEX2_MAX_SLOTS * 16];
static int g_next_mex2_pid = 10;

void ksys_init(void) {
    int i;
    for (i = 0; i < MAX_FD_TASKS * MAX_FDS; i++) {
        g_fd_type[i] = FD_NONE;
        g_fd_ino[i] = 0;
        g_fd_pos[i] = 0;
        g_fd_flags[i] = 0;
        g_fd_pipe[i] = 0;
    }
    for (i = 0; i < MAX_FD_TASKS; i++) {
        g_task_cwd[i] = 0;
        g_task_uid[i] = 0;
        g_task_gid[i] = 0;
        g_task_service[i] = 0;
        g_task_argc[i] = 0;
        g_task_argv[i] = (char **)0;
    }
    for (i = 0; i < MAX_PIPES; i++) {
        g_pipe_head[i] = 0; g_pipe_tail[i] = 0; g_pipe_cnt[i] = 0;
        g_pipe_readers[i] = 0; g_pipe_writers[i] = 0; g_pipe_fifo_ino[i] = 0;
    }
    for (i = 0; i < MAX_FD_TASKS * KSIG_NSIG; i++) g_sig_handlers[i] = KSIG_DFL;
    for (i = 0; i < MAX_FD_TASKS; i++) g_in_sig_deliver[i] = 0;
    for (i = 0; i < MAX_SHM; i++) {
        g_shm_key[i] = 0; g_shm_bank[i] = 0; g_shm_unlink[i] = 0; g_shm_refs[i] = 0;
    }
    for (i = 0; i < MAX_FD_TASKS * MAX_SHM; i++) g_shm_task_ref[i] = 0;
    for (i = 0; i < MAX_PTYS; i++) {
        g_pty_in_head[i] = 0; g_pty_in_tail[i] = 0; g_pty_in_cnt[i] = 0;
        g_pty_out_head[i] = 0; g_pty_out_tail[i] = 0; g_pty_out_cnt[i] = 0;
        g_pty_mrefs[i] = 0; g_pty_srefs[i] = 0;
        g_pty_raw[i] = 0; g_pty_cols[i] = 80; g_pty_rows[i] = 24;
        g_pty_eof[i] = 0;
    }
    for (i = 0; i < STAGE_DEPTHS; i++) { stage_used_set(i, 0); stage_own_set(i, 0); }
    for (i = 0; i < REAP_MAX; i++) poke(REAP_PID_ADDR(i), 0);
    poke(REAP_NEXT_PID, 0x40000000);
    for (i = 0; i < MEX2_MAX_SLOTS; i++) { mex2_pid_set(i, 0); mex2_own_set(i, 0); mex2_name_ptr(i)[0] = 0; }
    for (i = 0; i < PREEMPT_MAX_TASKS; i++) { g_ptask_pid[i] = 0; g_ptask_slot[i] = 0; }
    g_mex2_depth = 0;
    ksys_reset_stdio();
    vmm_map_win(SHRAM_WIN, TILE_SHRAM, 0);
    if (g_hw.shram_words >= 0x140000) {
        for (i = 0; i < MAX_PIPES; i++) {
            int k;
            for (k = 0; k < 6; k++) pipe_m_set(i, k, 0);
        }
        for (i = 0; i < MAX_PTYS; i++) {
            int k;
            for (k = 0; k < 12; k++) pty_m_set(i, k, 0);
            pty_m_set(i, 9, 80);
            pty_m_set(i, 10, 24);
        }
        for (i = 0; i < SMP_CTX_SLOTS; i++) poke(smp_ctx_base(i) + 0, 0);
        for (i = 0; i < 16; i++) poke(C0REQ_BASE + i, 0);
        poke(SHRAM_BASE + 0x1F000, 0);
    }
    kenv_init();
    poke(MAYNIX_ABI_MAGIC_ADDR, MAYNIX_ABI_MAGIC);
    poke(MAYNIX_ABI_SYS_ADDR, fn_addr(ksys_dispatch));
    poke(MAYNIX_ABI_ARCH_ADDR, hw_is_64bit() ? 64 : 32);
}

static int mexe_slot_words(void);
static int mexe_max_slots(void);

int mexe_exec_argv(int ino, int argc, char **argv, int *out_rc) {
    int irq = kirq_save();
    klock_acquire(KLOCK_MFS);
    if (ino <= 0 || !g_inodes[ino].used || g_inodes[ino].type != FT_BIN) {
        klock_release(KLOCK_MFS);
        kirq_restore(irq);
        return -1;
    }
    int ts = cur_task_slot();
    int prev_argc = g_task_argc[ts];
    char **prev_argv = g_task_argv[ts];
    int prev_uid = g_task_uid[ts];
    int prev_gid = g_task_gid[ts];
    g_task_argc[ts] = argc;
    g_task_argv[ts] = argv;

    int rc = 0;
    int hdr[MEXE_RES_HDR_WORDS];
    mexe_resource_req_t req[MEXE_RES_MAX_REQS];
    int payload_off = MEXE_HDR_WORDS;
    int nreq = 0, res_flags = 0;
    if (g_inodes[ino].size < MEXE_HDR_WORDS || mfs_read_at(ino, 0, hdr, MEXE_HDR_WORDS) != MEXE_HDR_WORDS ||
        (hdr[0] != MEXE_MAGIC && hdr[0] != MEXE_MAGIC_SH && hdr[0] != MEXE_MAGIC_RES)) {
        klock_release(KLOCK_MFS);
        k_puts("exec: bad MEXE magic\n");
        g_task_argc[ts] = prev_argc;
        g_task_argv[ts] = prev_argv;
        kirq_restore(irq);
        return -1;
    }
    if (hdr[0] == MEXE_MAGIC_RES) {
        if (g_inodes[ino].size < MEXE_RES_HDR_WORDS ||
            mfs_read_at(ino, MEXE_HDR_WORDS, hdr + MEXE_HDR_WORDS,
                        MEXE_RES_HDR_WORDS - MEXE_HDR_WORDS) != MEXE_RES_HDR_WORDS - MEXE_HDR_WORDS) {
            klock_release(KLOCK_MFS);
            k_puts("exec: truncated resource header\n");
            g_task_argc[ts] = prev_argc; g_task_argv[ts] = prev_argv;
            kirq_restore(irq);
            return -1;
        }
        payload_off = hdr[4]; nreq = hdr[5]; res_flags = hdr[7];
        if (nreq < 0 || nreq > MEXE_RES_MAX_REQS || hdr[6] != MEXE_RES_REQ_WORDS ||
            payload_off < MEXE_RES_HDR_WORDS + nreq * MEXE_RES_REQ_WORDS ||
            payload_off > g_inodes[ino].size ||
            (nreq && mfs_read_at(ino, MEXE_RES_HDR_WORDS, (int *)req,
                                 nreq * MEXE_RES_REQ_WORDS) != nreq * MEXE_RES_REQ_WORDS)) {
            klock_release(KLOCK_MFS);
            k_puts("exec: bad resource manifest\n");
            g_task_argc[ts] = prev_argc; g_task_argv[ts] = prev_argv;
            kirq_restore(irq);
            return -1;
        }
    }
    char exec_name[16];
    mfs_ino_get_name(ino, exec_name);
    klock_release(KLOCK_MFS);
    int want_arch = hw_is_64bit() ? 64 : 32;
    if (hdr[1] != want_arch) {
        k_puts("exec: wrong architecture\n");
        g_task_argc[ts] = prev_argc;
        g_task_argv[ts] = prev_argv;
        kirq_restore(irq);
        return -1;
    }
    int entry_off = hdr[2];
    int nwords    = hdr[3];
    int entry_addr = 0;
    int saved_portal[PORTAL_COUNT], portal_i;
    if (nreq) for (portal_i = 0; portal_i < PORTAL_COUNT; portal_i++)
        saved_portal[portal_i] = portal_cfg_get(portal_i);
    if (hdr[0] == MEXE_MAGIC_SH || (hdr[0] == MEXE_MAGIC_RES && (res_flags & MEXE_RES_F_SHRAM))) {
        if (nwords <= 0 || nwords > MEXE_SHRAM_MAX) {
            k_puts("exec: bad MEX2 size\n");
            g_task_argc[ts] = prev_argc;
            g_task_argv[ts] = prev_argv;
            kirq_restore(irq);
            return -1;
        }
        int max_s = mexe_max_slots();
        int prev_tile   = g_win_tile[USER_WIN_A];
        int prev_off    = g_win_off[USER_WIN_A];
        int prev_tile_b = g_win_tile[USER_WIN_B];
        int prev_off_b  = g_win_off[USER_WIN_B];
        int on_ap = (hw_core_id() != 0);
        int is_concurrent = (g_preempt_active || on_ap);
        int prev_pcb_sh = (!on_ap && g_preempt_active) ? proc_get_sh_off(g_cur_pid) : 0;
        int slot = -1;
        int sh_off = 0;
        int slot_cap = mexe_slot_words();
        int map_2win = 0;
        int map_3win = 0;
        klock_acquire(KLOCK_SYS);
        if (is_concurrent) {
            int fs = mexe_first_concurrent_slot();
            int si;
            for (si = fs; si < max_s; si++) {
                if (mex2_pid_get(si) == 0) { slot = si; break; }
            }
            if (slot < 0) {
                klock_release(KLOCK_SYS);
                k_puts("exec: no free MEX2 slot\n");
                g_task_argc[ts] = prev_argc;
                g_task_argv[ts] = prev_argv;
                kirq_restore(irq);
                return -1;
            }
        } else {
            int nest_lim = (g_hw.shram_words >= 0x140000) ? mexe_first_concurrent_slot() : max_s;
            int si;
            for (si = 0; si < nest_lim; si++) {
                if (mex2_pid_get(si) == 0) { slot = si; break; }
            }
            if (slot < 0) {
                klock_release(KLOCK_SYS);
                k_puts("exec: max nested MEX2 processes reached\n");
                g_task_argc[ts] = prev_argc;
                g_task_argv[ts] = prev_argv;
                kirq_restore(irq);
                return -1;
            }
        }
        sh_off = mexe_slot_sh_off(slot);
        if (!is_concurrent && nreq == 0 && g_hw.shram_words >= 0x1000000 && slot < 4) {
            sh_off   = 0x420000 + slot * 0x100000;
            slot_cap = 0x100000;
            if (!smp_any_mex2_active() && slot < 3) {
                if (hw_is_64bit() && strcmp(exec_name, "as") == 0) slot_cap = 0x300000;
                else if (strcmp(exec_name, "cc") == 0) slot_cap = 0x200000;
            }
        } else if (!is_concurrent && nreq == 0 && !hw_is_64bit() && g_hw.shram_words >= 0x140000 && slot < 3) {
            sh_off   = 0x40000 + slot * 0x40000;
            slot_cap = 0x40000;
            if (!smp_any_mex2_active() && (strcmp(exec_name, "cc") == 0 || strcmp(exec_name, "as") == 0)) {
                slot_cap = 0x80000;
            }
        }
        if (slot >= max_s || nwords > slot_cap) {
            klock_release(KLOCK_SYS);
            k_puts("exec: MEX2 exceeds SHRAM slot\n");
            g_task_argc[ts] = prev_argc;
            g_task_argv[ts] = prev_argv;
            kirq_restore(irq);
            return -1;
        }
        int own = on_ap ? smp_cur_pid() : (g_preempt_active ? g_cur_pid : 0);
        if (!is_concurrent) {
            if (slot + 1 > g_mex2_depth) g_mex2_depth = slot + 1;
        }
        mex2_own_set(slot, own);
        mex2_pid_set(slot, hw_core_id() * 100 + g_next_mex2_pid++);
        strncpy(mex2_name_ptr(slot), exec_name, 16);
        klock_release(KLOCK_SYS);
        int saved_tile[3], saved_off[3], w;
        int res_owner = 0x10000000 + hw_core_id() * 16 + slot;
        for (w = USER_WIN_A; w <= GFX_WIN; w++) {
            saved_tile[w - USER_WIN_A] = g_win_tile[w];
            saved_off[w - USER_WIN_A] = g_win_off[w];
        }
        if (nreq && res_bind_manifest(res_owner, req, nreq, USER_WIN_B, GFX_WIN) != 0) {
            mexe_free_slot(slot);
            k_puts("exec: required hardware unavailable\n");
            g_task_argc[ts] = prev_argc; g_task_argv[ts] = prev_argv;
            kirq_restore(irq);
            return -1;
        }
        if (!on_ap && g_preempt_active) proc_set_sh_off(g_cur_pid, sh_off);
        vmm_map_win(USER_WIN_A, TILE_SHRAM, sh_off);
        if (map_2win) vmm_map_win(USER_WIN_B, TILE_SHRAM, sh_off + WIN_SIZE);
        if (map_3win) vmm_map_win(GFX_WIN, TILE_SHRAM, sh_off + 2 * WIN_SIZE);
        int off = 0;
        while (off < nwords) {
            /* Release the filesystem lock between sectors. Account for the
             * variable-length executable header in the first sector. */
            int chunk = MFS_BLK_WORDS - ((payload_off + off) & (MFS_BLK_WORDS - 1));
            if (chunk > nwords - off) chunk = nwords - off;
            klock_acquire(KLOCK_MFS);
            int got = mfs_read_slot(ino, payload_off + off, off, chunk);
            klock_release(KLOCK_MFS);
            if (got != chunk) {
                k_puts("exec: read error\n");
                mexe_free_slot(slot);
                if (!on_ap && g_preempt_active) proc_set_sh_off(g_cur_pid, prev_pcb_sh);
                vmm_map_win(USER_WIN_A, prev_tile, prev_off);
                vmm_map_win(USER_WIN_B, prev_tile_b, prev_off_b);
                if (map_3win) vmm_map_win(GFX_WIN, saved_tile[GFX_WIN - USER_WIN_A], saved_off[GFX_WIN - USER_WIN_A]);
                if (nreq) {
                    res_release_pid(res_owner);
                    for (portal_i = 0; portal_i < PORTAL_COUNT; portal_i++)
                        portal_cfg_set(portal_i, saved_portal[portal_i]);
                    for (w = USER_WIN_B; w <= GFX_WIN; w++)
                        vmm_map_win(w, saved_tile[w - USER_WIN_A], saved_off[w - USER_WIN_A]);
                }
                g_task_argc[ts] = prev_argc;
                g_task_argv[ts] = prev_argv;
                kirq_restore(irq);
                return -1;
            }
            off += chunk;
        }
        if (entry_off >= 0x40) {
            int hbase = MEXE_SHRAM_BASE + ((nwords + 255) & ~255);
            int hend  = MEXE_SHRAM_BASE + slot_cap;
            if (hbase < hend) {
                poke(MEXE_SHRAM_BASE + 0x3D, hbase);
                poke(MEXE_SHRAM_BASE + 0x3E, 0x4D484550);
                poke(MEXE_SHRAM_BASE + 0x3F, hend);
            }
        }
        int debugging = kdebug_loaded(MEXE_SHRAM_BASE + entry_off, nwords, slot_cap);
        /* Synchronous executables share their caller's PID. Preserve banks the
         * caller already owns, but release banks allocated by this invocation. */
        int bank_owner = (on_ap ? smp_cur_pid() : g_cur_pid) + 1;
        int bank_was_owned[VMM_NUM_BANKS], bank_i;
        for (bank_i = VMM_USER_FIRST; bank_i < VMM_NUM_BANKS; bank_i++)
            bank_was_owned[bank_i] = vmm_bank_owner_get(bank_i) == bank_owner;
        kirq_restore(irq);
        rc = call_mexe_unwindable(MEXE_SHRAM_BASE + entry_off);
        if (debugging) kdebug_done();
        irq = kirq_save();
        for (bank_i = VMM_USER_FIRST; bank_i < VMM_NUM_BANKS; bank_i++)
            if (!bank_was_owned[bank_i] && vmm_bank_owner_get(bank_i) == bank_owner)
                vmm_bank_free(bank_i);
        mexe_free_slot(slot);
        if (!on_ap && g_preempt_active) proc_set_sh_off(g_cur_pid, prev_pcb_sh);
        vmm_map_win(USER_WIN_A, prev_tile, prev_off);
        vmm_map_win(USER_WIN_B, prev_tile_b, prev_off_b);
        if (map_3win) vmm_map_win(GFX_WIN, saved_tile[GFX_WIN - USER_WIN_A], saved_off[GFX_WIN - USER_WIN_A]);
        if (nreq) {
            res_release_pid(res_owner);
            for (portal_i = 0; portal_i < PORTAL_COUNT; portal_i++)
                portal_cfg_set(portal_i, saved_portal[portal_i]);
            for (w = USER_WIN_B; w <= GFX_WIN; w++)
                vmm_map_win(w, saved_tile[w - USER_WIN_A], saved_off[w - USER_WIN_A]);
        }
        g_task_argc[ts] = prev_argc;
        g_task_argv[ts] = prev_argv;
        g_task_uid[ts] = prev_uid;
        g_task_gid[ts] = prev_gid;
        kirq_restore(irq);
        if (out_rc) *out_rc = rc;
        return 0;
    } else {
        if (nwords <= 0 || nwords > MEXE_MAX_WORDS) {
            k_puts("exec: bad MEXE size\n");
            g_task_argc[ts] = prev_argc;
            g_task_argv[ts] = prev_argv;
            kirq_restore(irq);
            return -1;
        }
        int saved_tile[3], saved_off[3], w;
        int res_owner = 0x10000000 + hw_core_id() * 16 + g_mex2_depth;
        for (w = USER_WIN_A; w <= GFX_WIN; w++) {
            saved_tile[w - USER_WIN_A] = g_win_tile[w];
            saved_off[w - USER_WIN_A] = g_win_off[w];
        }
        if (nreq && res_bind_manifest(res_owner, req, nreq, USER_WIN_A, GFX_WIN) != 0) {
            k_puts("exec: required hardware unavailable\n");
            g_task_argc[ts] = prev_argc; g_task_argv[ts] = prev_argv;
            kirq_restore(irq);
            return -1;
        }
        klock_acquire(KLOCK_MFS);
        int m_got = mfs_read_at(ino, payload_off, g_exec_buf, nwords);
        klock_release(KLOCK_MFS);
        if (m_got != nwords) {
            k_puts("exec: read error\n");
            if (nreq) {
                res_release_pid(res_owner);
                for (portal_i = 0; portal_i < PORTAL_COUNT; portal_i++)
                    portal_cfg_set(portal_i, saved_portal[portal_i]);
                for (w = USER_WIN_A; w <= GFX_WIN; w++)
                    vmm_map_win(w, saved_tile[w - USER_WIN_A], saved_off[w - USER_WIN_A]);
            }
            g_task_argc[ts] = prev_argc;
            g_task_argv[ts] = prev_argv;
            kirq_restore(irq);
            return -1;
        }
        entry_addr = (int)(g_exec_buf + entry_off);
        kirq_restore(irq);
        rc = call_mexe_unwindable(entry_addr);
        irq = kirq_save();
        if (nreq) {
            res_release_pid(res_owner);
            for (portal_i = 0; portal_i < PORTAL_COUNT; portal_i++)
                portal_cfg_set(portal_i, saved_portal[portal_i]);
            for (w = USER_WIN_A; w <= GFX_WIN; w++)
                vmm_map_win(w, saved_tile[w - USER_WIN_A], saved_off[w - USER_WIN_A]);
        }
        g_task_argc[ts] = prev_argc;
        g_task_argv[ts] = prev_argv;
        kirq_restore(irq);
        if (out_rc) *out_rc = rc;
        return 0;
    }
    kirq_restore(irq);
    return -1;
}

int mexe_first_concurrent_slot(void) {
    if (g_hw.shram_words >= 0x1000000) return 4;
    if (g_hw.shram_words >= 0x140000)  return 3;
    return 2;
}

static int mexe_slot_words(void) {
    if (g_hw.shram_words >= 0x1000000) return 0x80000;  /* 512Kw (4 MB on 64b) per concurrent process */
    if (g_hw.shram_words >= 0x800000)  return 0x20000;  /* 128Kw */
    if (g_hw.shram_words >= 0x140000)  return 0x20000;  /* 128Kw per concurrent process on 32b */
    if (g_hw.shram_words >= 0x40000)   return 0x4000;   /*  16Kw on 256Kw SHRAM */
    return 0x2000;                                      /*   8Kw on 64Kw SHRAM */
}

int mexe_slot_sh_off(int slot) {
    /* >=16Mw SHRAM (MAYN64):
     *   slots 0..3 : non-preemptive nested 1Mw slots   [0x420000..0x81FFFF] (sh, wm, mde, spare)
     *   slots 4..13: concurrent preempt/SMP 512Kw slots [0x820000..0xD1FFFF] (10 concurrent!)
     *   0xD20000..0xE1FFFF: SMP_KIND_MEXE AP staging; 0xE20000..0xFFFFFF: user banks
     * >=1.25Mw SHRAM (MAYN32 2Mw):
     *   slots 0..2 : non-preemptive nested 256Kw slots [0x040000..0x0FFFFF] (sh, wm, mde)
     *   slots 3..8 : concurrent preempt/SMP 128Kw slots [0x100000..0x1BFFFF] (6 concurrent!)
     *   0x1C0000..0x1FFFFF: user banks */
    if (g_hw.shram_words >= 0x1000000) {
        if (slot < 4) return 0x420000 + slot * 0x100000;
        return 0x820000 + (slot - 4) * 0x80000;
    }
    if (g_hw.shram_words >= 0x800000)  return 0x420000 + slot * 0x20000;
    if (g_hw.shram_words >= 0x140000)  {
        if (slot < 3) return 0x40000 + slot * 0x40000;
        return 0x100000 + (slot - 3) * 0x20000;
    }
    if (g_hw.shram_words >= 0x40000)   return 0x14000  + slot * 0x4000;
    return 0x8000 + slot * 0x2000;
}

static int mexe_max_slots(void) {
    if (g_hw.shram_words >= 0x1000000) {
        return (14 < MEX2_MAX_SLOTS) ? 14 : MEX2_MAX_SLOTS;
    }
    if (g_hw.shram_words >= 0x800000) {
        int m = (g_hw.shram_words - 0x420000 - 0x40000) >> 17;
        return (m < MEX2_MAX_SLOTS) ? m : MEX2_MAX_SLOTS;
    }
    if (g_hw.shram_words >= 0x140000) {
        /* 2Mw: slots 0..2 nested (0x40000..0xFFFFF), slots 3..8 concurrent (0x100000..0x1BFFFF) */
        int avail = g_hw.shram_words - 0x100000 - 0x40000;
        int m = (avail > 0) ? (3 + (avail >> 17)) : 0;
        return (m < MEX2_MAX_SLOTS) ? m : MEX2_MAX_SLOTS;
    }
    if (g_hw.shram_words >= 0x40000) {
        int m = (g_hw.shram_words - 0x18000 - 0x14000) >> 14;
        return (m < MEX2_MAX_SLOTS) ? m : MEX2_MAX_SLOTS;
    }
    return 0; /* Compact SHRAM reserves 0x8000..0xEFFF for user banks. */
}

void ksys_set_argv(int argc, char **argv) {
    int ts = cur_task_slot();
    g_task_argc[ts] = argc;
    g_task_argv[ts] = argv;
}

int mexe_load_slot(int ino, int slot, int *out_entry) {
    if (slot < 0 || slot >= MEX2_MAX_SLOTS) return -1;
    int hdr[MEXE_HDR_WORDS];
    int slot_cap = mexe_slot_words();
    int max_s    = mexe_max_slots();
    if (slot >= max_s) return -1;
    int irq = kirq_save();
    klock_acquire(KLOCK_MFS);
    if (ino <= 0 || !g_inodes[ino].used || g_inodes[ino].type != FT_BIN ||
        g_inodes[ino].size < MEXE_HDR_WORDS ||
        mfs_read_at(ino, 0, hdr, MEXE_HDR_WORDS) != MEXE_HDR_WORDS) {
        klock_release(KLOCK_MFS);
        kirq_restore(irq);
        return -1;
    }
    if (hdr[0] != MEXE_MAGIC_SH) {
        klock_release(KLOCK_MFS);
        kirq_restore(irq);
        return -1;
    }
    int want_arch = hw_is_64bit() ? 64 : 32;
    if (hdr[1] != want_arch) {
        klock_release(KLOCK_MFS);
        kirq_restore(irq);
        return -1;
    }
    int entry_off = hdr[2];
    int nwords    = hdr[3];
    if (nwords <= 0 || nwords > slot_cap) {
        klock_release(KLOCK_MFS);
        kirq_restore(irq);
        return -1;
    }
    char nm[16];
    mfs_ino_get_name(ino, nm);

    int prev_tile = g_win_tile[USER_WIN_A];
    int prev_off  = g_win_off[USER_WIN_A];
    int sh_off    = mexe_slot_sh_off(slot);
    vmm_map_win(USER_WIN_A, TILE_SHRAM, sh_off);
    int got = mfs_read_slot(ino, MEXE_HDR_WORDS, 0, nwords);
    klock_release(KLOCK_MFS);
    if (got != nwords) {
        vmm_map_win(USER_WIN_A, prev_tile, prev_off);
        kirq_restore(irq);
        return -1;
    }
    if (entry_off >= 0x40) {
        int hbase = MEXE_SHRAM_BASE + ((nwords + 255) & ~255);
        int hend  = MEXE_SHRAM_BASE + slot_cap;
        if (hbase < hend) {
            poke(MEXE_SHRAM_BASE + 0x3D, hbase);
            poke(MEXE_SHRAM_BASE + 0x3E, 0x4D484550);
            poke(MEXE_SHRAM_BASE + 0x3F, hend);
        }
    }
    vmm_map_win(USER_WIN_A, prev_tile, prev_off);
    klock_acquire(KLOCK_SYS);
    mex2_pid_set(slot, hw_core_id() * 100 + g_next_mex2_pid++);
    strncpy(mex2_name_ptr(slot), nm, 16);
    if (slot < mexe_first_concurrent_slot() && slot + 1 > g_mex2_depth) g_mex2_depth = slot + 1;
    klock_release(KLOCK_SYS);
    kirq_restore(irq);
    if (out_entry) *out_entry = MEXE_SHRAM_BASE + entry_off;
    return 0;
}

void mexe_free_slot(int slot) {
    if (slot < 0 || slot >= MEX2_MAX_SLOTS) return;
    int irq = kirq_save();
    klock_acquire(KLOCK_SYS);
    mex2_pid_set(slot, 0);
    mex2_own_set(slot, 0);
    mex2_name_ptr(slot)[0] = 0;
    while (g_mex2_depth > 0 && mex2_pid_get(g_mex2_depth - 1) == 0) g_mex2_depth--;
    klock_release(KLOCK_SYS);
    kirq_restore(irq);
}

int mexe_exec(int ino, int *out_rc) {
    return mexe_exec_argv(ino, 0, (char **)0, out_rc);
}
