#include "syscall.h"
#include "io.h"
#include "proc.h"
#include "kmem.h"
#include "vmm.h"
#include "res.h"
#include "../drivers/math_hw.h"
#include "../drivers/fb.h"
#include "../drivers/smp.h"
#include "../user/wm.h"
#include "../user/sh.h"

int g_exec_buf[KEXEC_BUF_WORDS];
static int g_gfx_x;
static int g_gfx_y;
static int g_gfx_bg;

#define MAX_FDS    64
#define FD_NONE    0
#define FD_CONSOLE 1
#define FD_FILE    2
#define FD_NULL    3
#define FD_PIPE_R  4
#define FD_PIPE_W  5
#define FD_TTY     6

#ifdef __MAYN64__
#define MAX_PIPES  16
#define KPIPE_CAP  4096
#else
#define MAX_PIPES  8
#define KPIPE_CAP  1024
#endif

static int  g_fd_type[MAX_FDS];
static int  g_fd_ino[MAX_FDS];
static int  g_fd_pos[MAX_FDS];
static int  g_fd_flags[MAX_FDS];
static int  g_fd_pipe[MAX_FDS];

/* Pipe ring buffers in kernel SHRAM block (0x12000..0x1FFFF when >=1.25Mw, else LRAM) */
static char g_pipe_lram[2 * 128];
static int  g_pipe_head[MAX_PIPES];
static int  g_pipe_tail[MAX_PIPES];
static int  g_pipe_next;

static char *pipe_buf_ptr(int pid) {
    if (g_hw.shram_words >= 0x140000) {
        return (char *)(SHRAM_BASE + 0x12000 + (pid % MAX_PIPES) * KPIPE_CAP);
    }
    return &g_pipe_lram[(pid & 1) * 128];
}

static int pipe_cap(void) {
    return (g_hw.shram_words >= 0x140000) ? KPIPE_CAP : 128;
}

static int    g_cur_argc;
static char **g_cur_argv;
#define g_sys_src ((char *)(SHRAM_BASE + 0x0400)) /* 1024w in SHRAM Bank 0 (0 LRAM!) */

static int fd_alloc(int min_fd) {
    int fd;
    for (fd = min_fd; fd < MAX_FDS; fd++) {
        if (g_fd_type[fd] == FD_NONE) return fd;
    }
    return -1;
}

static int ksys_dup(int oldfd) {
    if (oldfd < 0 || oldfd >= MAX_FDS || g_fd_type[oldfd] == FD_NONE) return -1;
    int nfd = fd_alloc(0);
    if (nfd < 0) return -1;
    g_fd_type[nfd]  = g_fd_type[oldfd];
    g_fd_ino[nfd]   = g_fd_ino[oldfd];
    g_fd_pos[nfd]   = g_fd_pos[oldfd];
    g_fd_flags[nfd] = g_fd_flags[oldfd];
    g_fd_pipe[nfd]  = g_fd_pipe[oldfd];
    return nfd;
}

static int ksys_dup2(int oldfd, int newfd) {
    if (oldfd < 0 || oldfd >= MAX_FDS || g_fd_type[oldfd] == FD_NONE) return -1;
    if (newfd < 0 || newfd >= MAX_FDS) return -1;
    if (oldfd == newfd) return newfd;
    g_fd_type[newfd]  = g_fd_type[oldfd];
    g_fd_ino[newfd]   = g_fd_ino[oldfd];
    g_fd_pos[newfd]   = g_fd_pos[oldfd];
    g_fd_flags[newfd] = g_fd_flags[oldfd];
    g_fd_pipe[newfd]  = g_fd_pipe[oldfd];
    return newfd;
}

static int ksys_pipe(int *fds) {
    if (!fds) return -1;
    int rfd = fd_alloc(3);
    if (rfd < 0) return -1;
    g_fd_type[rfd] = FD_PIPE_R;
    int wfd = fd_alloc(3);
    if (wfd < 0) { g_fd_type[rfd] = FD_NONE; return -1; }
    int pid = g_pipe_next % MAX_PIPES;
    g_pipe_next++;
    g_pipe_head[pid] = 0;
    g_pipe_tail[pid] = 0;
    g_fd_type[rfd] = FD_PIPE_R; g_fd_pipe[rfd] = pid; g_fd_ino[rfd] = 0; g_fd_pos[rfd] = 0;
    g_fd_type[wfd] = FD_PIPE_W; g_fd_pipe[wfd] = pid; g_fd_ino[wfd] = 0; g_fd_pos[wfd] = 0;
    fds[0] = rfd;
    fds[1] = wfd;
    return 0;
}

void ksys_reset_stdio(void) {
    g_fd_type[STDIN_FILENO]  = FD_CONSOLE; g_fd_ino[STDIN_FILENO]  = 0; g_fd_pos[STDIN_FILENO]  = 0;
    g_fd_type[STDOUT_FILENO] = FD_CONSOLE; g_fd_ino[STDOUT_FILENO] = 0; g_fd_pos[STDOUT_FILENO] = 0;
    g_fd_type[STDERR_FILENO] = FD_CONSOLE; g_fd_ino[STDERR_FILENO] = 0; g_fd_pos[STDERR_FILENO] = 0;
}

static int ksys_open(const char *path, int flags) {
    if (!path) return -1;
    if (k_strcmp(path, "/dev/stdin") == 0)  return ksys_dup(STDIN_FILENO);
    if (k_strcmp(path, "/dev/stdout") == 0) return ksys_dup(STDOUT_FILENO);
    if (k_strcmp(path, "/dev/stderr") == 0) return ksys_dup(STDERR_FILENO);
    if (k_strcmp(path, "/dev/null") == 0) {
        int fd = fd_alloc(3);
        if (fd < 0) return -1;
        g_fd_type[fd] = FD_NULL; g_fd_ino[fd] = 0; g_fd_pos[fd] = 0; g_fd_flags[fd] = flags;
        return fd;
    }
    if (k_strcmp(path, "/dev/console") == 0) {
        int fd = fd_alloc(3);
        if (fd < 0) return -1;
        g_fd_type[fd] = FD_CONSOLE; g_fd_ino[fd] = 0; g_fd_pos[fd] = 0; g_fd_flags[fd] = flags;
        return fd;
    }
    if (k_strcmp(path, "/dev/tty") == 0) {
        int fd = fd_alloc(3);
        if (fd < 0) return -1;
        g_fd_type[fd] = FD_TTY; g_fd_ino[fd] = 0; g_fd_pos[fd] = 0; g_fd_flags[fd] = flags;
        return fd;
    }

    int ino = mfs_resolve(g_cwd, path);
    if (ino < 0 && (flags & O_CREAT)) {
        ino = mfs_create(g_cwd, path, FT_FILE);
    }
    if (ino < 0 || g_inodes[ino].type == FT_DIR) return -1;
    if ((flags & O_TRUNC) && g_inodes[ino].entry_fn == 0) {
        mfs_truncate(ino);
    }
    int fd = fd_alloc(3);
    if (fd < 0) return -1;
    g_fd_type[fd]  = FD_FILE;
    g_fd_ino[fd]   = ino;
    g_fd_pos[fd]   = (flags & O_APPEND) ? g_inodes[ino].size : 0;
    g_fd_flags[fd] = flags;
    return fd;
}

int ksys_read_fd(int fd, char *buf, int len) {
    if (fd < 0 || fd >= MAX_FDS || len <= 0) return -1;
    int t = g_fd_type[fd];
    if (t == FD_NONE) return -1;
    if (t == FD_NULL || t == FD_TTY) return 0;
    if (t == FD_CONSOLE) {
        int i;
        for (i = 0; i < len; i++) {
            int c = getc();
            if (c < 0) break;
            buf[i] = c;
        }
        return i;
    }
    if (t == FD_PIPE_R) {
        int pid = g_fd_pipe[fd];
        char *pbuf = pipe_buf_ptr(pid);
        int got = 0;
        while (got < len && g_pipe_head[pid] < g_pipe_tail[pid]) {
            buf[got++] = pbuf[g_pipe_head[pid]++];
        }
        return got;
    }
    if (t == FD_FILE) {
        int ino = g_fd_ino[fd];
        if (g_inodes[ino].type == FT_DEV || g_inodes[ino].entry_fn != 0) return 0;
        int got = mfs_read_bytes(ino, g_fd_pos[fd], buf, len);
        if (got > 0) g_fd_pos[fd] += got;
        return got;
    }
    return -1;
}

int ksys_write_fd(int fd, const char *buf, int len) {
    if (fd < 0 || fd >= MAX_FDS || len <= 0) return -1;
    int t = g_fd_type[fd];
    if (t == FD_NONE) return -1;
    if (t == FD_NULL) return len;
    if (t == FD_CONSOLE) {
        int i;
        for (i = 0; i < len; i++) putc(buf[i]);
        return len;
    }
    if (t == FD_TTY) {
        int i;
        for (i = 0; i < len; i++) wm_term_putc(buf[i]);
        return len;
    }
    if (t == FD_PIPE_W) {
        int pid = g_fd_pipe[fd];
        char *pbuf = pipe_buf_ptr(pid);
        int cap = pipe_cap();
        int put = 0;
        while (put < len && g_pipe_tail[pid] < cap - 1) {
            pbuf[g_pipe_tail[pid]++] = buf[put++];
        }
        return put;
    }
    if (t == FD_FILE) {
        int ino = g_fd_ino[fd];
        if (g_inodes[ino].type == FT_DEV) return len;
        if (g_inodes[ino].entry_fn != 0) return -1;
        if (g_fd_pos[fd] == 0 && len >= 1 &&
            (buf[0] == MEXE_MAGIC || buf[0] == MEXE_MAGIC_SH || buf[0] == MEXE_MAGIC_RES)) {
            g_inodes[ino].type = FT_BIN;
        }
        int put = mfs_write_bytes(ino, g_fd_pos[fd], buf, len);
        if (put > 0) g_fd_pos[fd] += put;
        return put;
    }
    return -1;
}

static int ksys_stat(const char *path, mstat_t *st) {
    int ino = mfs_resolve(g_cwd, path);
    if (ino < 0 || !st) return -1;
    st->type = g_inodes[ino].type;
    st->size = g_inodes[ino].size;
    st->ino  = ino;
    return 0;
}

static int ksys_readdir(const char *dir_path, int idx, char *name_out) {
    int dir = (dir_path && dir_path[0]) ? mfs_resolve(g_cwd, dir_path) : g_cwd;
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

static int ksys_read_src_cstr(const char *path) {
    int ino = mfs_resolve(g_cwd, path);
    if (ino < 0 || g_inodes[ino].type != FT_FILE) return -1;
    int n = g_inodes[ino].size;
    if (n >= MFS_DATA_CAP) n = MFS_DATA_CAP - 1;
    int got = mfs_read_bytes(ino, 0, g_sys_src, n);
    if (got < 0) return -1;
    g_sys_src[got] = 0;
    return got;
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
    (void)code;
}

int ksys_dispatch(int num, int a0, int a1, int a2) {
    if (num == SYS_EXIT)       { ksys_do_exit(a0); return a0; }
    if (num == SYS_PUTC)       { k_putc(a0); return 0; }
    if (num == SYS_PUTINT)     { k_putint(a0); return 0; }
    if (num == SYS_PUTS)       { k_puts((char *)a0); return 0; }
    if (num == SYS_GETC)       { return k_getc_in(); }
    if (num == SYS_OPEN)       { return ksys_open((const char *)a0, a1); }
    if (num == SYS_CLOSE)      { if (a0 >= 0 && a0 < MAX_FDS) g_fd_type[a0] = FD_NONE; return 0; }
    if (num == SYS_DUP)        { return ksys_dup(a0); }
    if (num == SYS_DUP2)       { return ksys_dup2(a0, a1); }
    if (num == SYS_PIPE)       { return ksys_pipe((int *)a0); }
    if (num == SYS_READ)       { return ksys_read_fd(a0, (char *)a1, a2); }
    if (num == SYS_WRITE)      { return ksys_write_fd(a0, (const char *)a1, a2); }
    if (num == SYS_UNLINK)     { return mfs_unlink(g_cwd, (const char *)a0); }
    if (num == SYS_MKDIR)      { return mfs_mkdir(g_cwd, (const char *)a0); }
    if (num == SYS_CHDIR)      {
        int ino = mfs_resolve(g_cwd, (const char *)a0);
        if (ino < 0 || g_inodes[ino].type != FT_DIR) return -1;
        g_cwd = ino;
        return 0;
    }
    if (num == SYS_RENAME)     { return mfs_rename(g_cwd, (const char *)a0, (const char *)a1); }
    if (num == SYS_STAT)       { return ksys_stat((const char *)a0, (mstat_t *)a1); }
    if (num == SYS_READDIR)    { return ksys_readdir((const char *)a0, a1, (char *)a2); }
    if (num == SYS_GETCWD)     { mfs_pwd_str(g_cwd, (char *)a0); return 0; }
    if (num == SYS_ARGC)       { return g_cur_argc; }
    if (num == SYS_ARGV)       { return (a0 >= 0 && a0 < g_cur_argc) ? (int)g_cur_argv[a0] : 0; }
    if (num == SYS_GETPID)     { return g_cur_pid; }
    if (num == SYS_TICKS)      { return hw_cycles(); }
    if (num == SYS_SYNC)       { return mfs_sync(); }
    if (num == SYS_BANK_ALLOC) { return vmm_bank_alloc(g_cur_pid + 1); }
    if (num == SYS_BANK_FREE)  { return vmm_bank_free(a0); }
    if (num == SYS_BANK_MAP)   { return vmm_map_user_bank(a0, a1); }
    if (num == SYS_SDIV)       { return drv_sdiv(a0, a1); }
    if (num == SYS_SMOD)       { return drv_smod(a0, a1); }
    if (num == SYS_GFX) {
        if (a0 == 0)  { drv_fb_clear(a1); return 0; }
        if (a0 == 1)  { drv_fb_present(); return 0; }
        if (a0 == 2)  { return drv_fb_width(); }
        if (a0 == 3)  { return drv_fb_height(); }
        if (a0 == 4)  { drv_fb_set_mode(a1, a2); return 0; }
        if (a0 == 5)  { g_gfx_x = a1; g_gfx_y = a2; return 0; }
        if (a0 == 6)  { drv_fb_rect(g_gfx_x, g_gfx_y, (a1 >> 16) & 0xFFFF, a1 & 0xFFFF, a2); return 0; }
        if (a0 == 7)  { drv_fb_box(g_gfx_x, g_gfx_y, (a1 >> 16) & 0xFFFF, a1 & 0xFFFF, a2); return 0; }
        if (a0 == 8)  { drv_fb_text(g_gfx_x, g_gfx_y, (const char *)a1, a2, g_gfx_bg); return 0; }
        if (a0 == 9)  { g_gfx_bg = a1; return 0; }
        if (a0 == 10) { drv_fb_char(g_gfx_x, g_gfx_y, a1, a2, g_gfx_bg); return 0; }
        if (a0 == 11) { return drv_ps2_count(); }
        if (a0 == 12) { return drv_ps2_pop(); }
        if (a0 == 13) { return drv_ps2_wait(); }
        return -1;
    }
    if (num == SYS_SYSINFO) {
        hwinfo_t *dst = (hwinfo_t *)a0;
        if (!dst) return -1;
        k_memcpy(dst, &g_hw, sizeof(hwinfo_t));
        dst->mfs_total_blks = g_mfs_total_blks;
        dst->mfs_used_blks  = g_mfs_used_blks;
        dst->busy_divs      = res_count_busy(R_KIND_DIV);
        dst->busy_fpus      = res_count_busy(R_KIND_FPU);
        dst->busy_xalus     = res_count_busy(R_KIND_XALU);
        dst->busy_dmas      = res_count_busy(R_KIND_DMA);
        return 0;
    }
    if (num == SYS_LSEEK) {
        int fd = a0, off = a1, whence = a2;
        if (fd < 0 || fd >= MAX_FDS || g_fd_type[fd] != FD_FILE) return -1;
        int ino = g_fd_ino[fd];
        int npos = g_fd_pos[fd];
        if (whence == SEEK_SET) npos = off;
        else if (whence == SEEK_CUR) npos += off;
        else if (whence == SEEK_END) npos = g_inodes[ino].size + off;
        if (npos < 0) npos = 0;
        g_fd_pos[fd] = npos;
        return npos;
    }
    if (num == SYS_RES_REQ) { return res_acquire_unit(a0, g_cur_pid + 1); }
    if (num == SYS_RES_REL) { res_release_unit(a0, a1, g_cur_pid + 1); return 0; }
    if (num == SYS_WM)      { return wm_server_call(a0, a1, a2); }
    if (num == SYS_SH_EXEC) { proc_irq_mask(); sh_exec_line((const char *)a0); proc_irq_unmask(); return 0; }
    if (num == SYS_GETENV)  { return (int)kenv_get((const char *)a0); }
    if (num == SYS_SETENV)  { return kenv_set((const char *)a0, (const char *)a1, a2); }
    if (num == SYS_UNSETENV){ return kenv_unset((const char *)a0); }
    if (num == SYS_ENV_AT)  { return kenv_at(a0, (char *)a1, a2); }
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
        if (kp[0] && k_strcmp(kp, name) == 0) return kenv_val_ptr(s);
    }
    return (char *)0;
}

int kenv_set(const char *name, const char *val, int overwrite) {
    if (!name || !name[0] || !val) return -1;
    int s, free_s = -1;
    for (s = 0; s < ENV_MAX_SLOTS; s++) {
        char *kp = kenv_key_ptr(s);
        if (kp[0] == 0) { if (free_s < 0) free_s = s; }
        else if (k_strcmp(kp, name) == 0) {
            if (!overwrite) return 0;
            k_strncpy(kenv_val_ptr(s), val, ENV_VAL_CAP);
            return 0;
        }
    }
    if (free_s < 0) return -1;
    k_strncpy(kenv_key_ptr(free_s), name, ENV_KEY_CAP);
    k_strncpy(kenv_val_ptr(free_s), val, ENV_VAL_CAP);
    return 0;
}

int kenv_unset(const char *name) {
    if (!name || !name[0]) return -1;
    int s;
    for (s = 0; s < ENV_MAX_SLOTS; s++) {
        char *kp = kenv_key_ptr(s);
        if (kp[0] && k_strcmp(kp, name) == 0) { kp[0] = 0; return 0; }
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
    for (i = 0; i < MAX_FDS; i++) g_fd_type[i] = FD_NONE;
    for (i = 0; i < MEX2_MAX_SLOTS; i++) { g_mex2_pid[i] = 0; g_mex2_name[i * 16] = 0; }
    g_mex2_depth = 0;
    ksys_reset_stdio();
    vmm_map_win(SHRAM_WIN, TILE_SHRAM, 0);
    kenv_init();
    poke(MAYNIX_ABI_MAGIC_ADDR, MAYNIX_ABI_MAGIC);
    poke(MAYNIX_ABI_SYS_ADDR, fn_addr(ksys_dispatch));
    poke(MAYNIX_ABI_ARCH_ADDR, hw_is_64bit() ? 64 : 32);
}

static int g_mexe_io_tmp[64];

static int mexe_slot_words(void);
static int mexe_max_slots(void);

int mexe_exec_argv(int ino, int argc, char **argv, int *out_rc) {
    if (ino <= 0 || !g_inodes[ino].used || g_inodes[ino].type != FT_BIN) return -1;
    int prev_argc = g_cur_argc;
    char **prev_argv = g_cur_argv;
    g_cur_argc = argc;
    g_cur_argv = argv;

    int rc = 0;
    if (g_inodes[ino].entry_fn != 0) {
        /* Resident MEXT system binary */
        rc = call_addr(g_inodes[ino].entry_fn);
        g_cur_argc = prev_argc;
        g_cur_argv = prev_argv;
        if (out_rc) *out_rc = rc;
        return 0;
    }
    int hdr[MEXE_RES_HDR_WORDS];
    mexe_resource_req_t req[MEXE_RES_MAX_REQS];
    int payload_off = MEXE_HDR_WORDS;
    int nreq = 0, res_flags = 0;
    if (g_inodes[ino].size < MEXE_HDR_WORDS || mfs_read_at(ino, 0, hdr, MEXE_HDR_WORDS) != MEXE_HDR_WORDS ||
        (hdr[0] != MEXE_MAGIC && hdr[0] != MEXE_MAGIC_SH && hdr[0] != MEXE_MAGIC_RES)) {
        k_puts("exec: bad MEXE magic\n");
        g_cur_argc = prev_argc;
        g_cur_argv = prev_argv;
        return -1;
    }
    if (hdr[0] == MEXE_MAGIC_RES) {
        if (g_inodes[ino].size < MEXE_RES_HDR_WORDS ||
            mfs_read_at(ino, MEXE_HDR_WORDS, hdr + MEXE_HDR_WORDS,
                        MEXE_RES_HDR_WORDS - MEXE_HDR_WORDS) != MEXE_RES_HDR_WORDS - MEXE_HDR_WORDS) {
            k_puts("exec: truncated resource header\n");
            g_cur_argc = prev_argc; g_cur_argv = prev_argv; return -1;
        }
        payload_off = hdr[4]; nreq = hdr[5]; res_flags = hdr[7];
        if (nreq < 0 || nreq > MEXE_RES_MAX_REQS || hdr[6] != MEXE_RES_REQ_WORDS ||
            payload_off < MEXE_RES_HDR_WORDS + nreq * MEXE_RES_REQ_WORDS ||
            payload_off > g_inodes[ino].size ||
            (nreq && mfs_read_at(ino, MEXE_RES_HDR_WORDS, (int *)req,
                                 nreq * MEXE_RES_REQ_WORDS) != nreq * MEXE_RES_REQ_WORDS)) {
            k_puts("exec: bad resource manifest\n");
            g_cur_argc = prev_argc; g_cur_argv = prev_argv; return -1;
        }
    }
    int want_arch = hw_is_64bit() ? 64 : 32;
    if (hdr[1] != want_arch) {
        k_puts("exec: wrong architecture\n");
        g_cur_argc = prev_argc;
        g_cur_argv = prev_argv;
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
            g_cur_argc = prev_argc;
            g_cur_argv = prev_argv;
            return -1;
        }
        if (g_mex2_depth >= MEX2_MAX_SLOTS) {
            k_puts("exec: max nested MEX2 processes reached\n");
            g_cur_argc = prev_argc;
            g_cur_argv = prev_argv;
            return -1;
        }
        int prev_tile   = g_win_tile[USER_WIN_A];
        int prev_off    = g_win_off[USER_WIN_A];
        int prev_tile_b = g_win_tile[USER_WIN_B];
        int prev_off_b  = g_win_off[USER_WIN_B];
        int slot = g_mex2_depth;
        int sh_off   = mexe_slot_sh_off(slot);
        int slot_cap = mexe_slot_words();
        int max_s    = mexe_max_slots();
        int map_2win = 0;
        int map_3win = 0;
        char exec_name[16];
        mfs_ino_get_name(ino, exec_name);
        if (!g_preempt_active && nreq == 0 && hw_is_64bit() &&
            g_hw.shram_words >= 0x1000000 && slot < 3 &&
            strcmp(exec_name, "as") == 0) {
            sh_off = 0x420000 + slot * 0x300000;
            slot_cap = 0x300000;
            max_s = 3;
        } else if (!g_preempt_active && nreq == 0 && g_hw.shram_words >= 0x1000000 && slot < 4) {
            sh_off   = 0x420000 + slot * 0x200000;
            slot_cap = 0x200000;
            max_s    = 4;
        } else if (!g_preempt_active && nreq == 0 && !hw_is_64bit() && g_hw.shram_words >= 0x200000 && slot < 3) {
            sh_off   = 0x40000 + slot * 0x80000;
            slot_cap = 0x80000;
            max_s    = 3;
        }
        if (slot >= max_s || nwords > slot_cap) {
            k_puts("exec: MEX2 exceeds SHRAM slot\n");
            g_cur_argc = prev_argc;
            g_cur_argv = prev_argv;
            return -1;
        }
        int saved_tile[3], saved_off[3], w;
        int res_owner = 1000 + hw_core_id() * 16 + g_mex2_depth;
        for (w = USER_WIN_A; w <= GFX_WIN; w++) {
            saved_tile[w - USER_WIN_A] = g_win_tile[w];
            saved_off[w - USER_WIN_A] = g_win_off[w];
        }
        if (nreq && res_bind_manifest(res_owner, req, nreq, USER_WIN_B, GFX_WIN) != 0) {
            k_puts("exec: required hardware unavailable\n");
            g_cur_argc = prev_argc; g_cur_argv = prev_argv; return -1;
        }
        g_mex2_depth++;
        g_mex2_pid[slot] = g_next_mex2_pid++;
        mfs_ino_get_name(ino, &g_mex2_name[slot * 16]);
        vmm_map_win(USER_WIN_A, TILE_SHRAM, sh_off);
        if (map_2win) vmm_map_win(USER_WIN_B, TILE_SHRAM, sh_off + WIN_SIZE);
        if (map_3win) vmm_map_win(GFX_WIN, TILE_SHRAM, sh_off + 2 * WIN_SIZE);
        int off = 0;
        while (off < nwords) {
            int chunk = (nwords - off < 64) ? (nwords - off) : 64;
            if (mfs_read_at(ino, payload_off + off, g_mexe_io_tmp, chunk) != chunk) {
                k_puts("exec: read error\n");
                g_mex2_pid[slot] = 0;
                g_mex2_name[slot * 16] = 0;
                g_mex2_depth--;
                vmm_map_win(USER_WIN_A, prev_tile, prev_off);
                if (map_2win) vmm_map_win(USER_WIN_B, prev_tile_b, prev_off_b);
                if (map_3win) vmm_map_win(GFX_WIN, saved_tile[GFX_WIN - USER_WIN_A], saved_off[GFX_WIN - USER_WIN_A]);
                if (nreq) {
                    res_release_pid(res_owner);
                    for (portal_i = 0; portal_i < PORTAL_COUNT; portal_i++)
                        portal_cfg_set(portal_i, saved_portal[portal_i]);
                    for (w = USER_WIN_B; w <= GFX_WIN; w++)
                        vmm_map_win(w, saved_tile[w - USER_WIN_A], saved_off[w - USER_WIN_A]);
                }
                g_cur_argc = prev_argc;
                g_cur_argv = prev_argv;
                return -1;
            }
            int k;
            for (k = 0; k < chunk; k++) poke(MEXE_SHRAM_BASE + off + k, g_mexe_io_tmp[k]);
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
        rc = call_mexe_unwindable(MEXE_SHRAM_BASE + entry_off);
        g_mex2_pid[slot] = 0;
        g_mex2_name[slot * 16] = 0;
        g_mex2_depth--;
        vmm_map_win(USER_WIN_A, prev_tile, prev_off);
        if (map_2win) vmm_map_win(USER_WIN_B, prev_tile_b, prev_off_b);
        if (map_3win) vmm_map_win(GFX_WIN, saved_tile[GFX_WIN - USER_WIN_A], saved_off[GFX_WIN - USER_WIN_A]);
        if (nreq) {
            res_release_pid(res_owner);
            for (portal_i = 0; portal_i < PORTAL_COUNT; portal_i++)
                portal_cfg_set(portal_i, saved_portal[portal_i]);
            for (w = USER_WIN_B; w <= GFX_WIN; w++)
                vmm_map_win(w, saved_tile[w - USER_WIN_A], saved_off[w - USER_WIN_A]);
        }
        g_cur_argc = prev_argc;
        g_cur_argv = prev_argv;
        if (out_rc) *out_rc = rc;
        return 0;
    } else {
        if (nwords <= 0 || nwords > MEXE_MAX_WORDS) {
            k_puts("exec: bad MEXE size\n");
            g_cur_argc = prev_argc;
            g_cur_argv = prev_argv;
            return -1;
        }
        int saved_tile[3], saved_off[3], w;
        int res_owner = 1000 + hw_core_id() * 16 + g_mex2_depth;
        for (w = USER_WIN_A; w <= GFX_WIN; w++) {
            saved_tile[w - USER_WIN_A] = g_win_tile[w];
            saved_off[w - USER_WIN_A] = g_win_off[w];
        }
        if (nreq && res_bind_manifest(res_owner, req, nreq, USER_WIN_A, GFX_WIN) != 0) {
            k_puts("exec: required hardware unavailable\n");
            g_cur_argc = prev_argc; g_cur_argv = prev_argv; return -1;
        }
        if (mfs_read_at(ino, payload_off, g_exec_buf, nwords) != nwords) {
            k_puts("exec: read error\n");
            if (nreq) {
                res_release_pid(res_owner);
                for (portal_i = 0; portal_i < PORTAL_COUNT; portal_i++)
                    portal_cfg_set(portal_i, saved_portal[portal_i]);
                for (w = USER_WIN_A; w <= GFX_WIN; w++)
                    vmm_map_win(w, saved_tile[w - USER_WIN_A], saved_off[w - USER_WIN_A]);
            }
            g_cur_argc = prev_argc;
            g_cur_argv = prev_argv;
            return -1;
        }
        entry_addr = (int)(g_exec_buf + entry_off);
        rc = call_mexe_unwindable(entry_addr);
        if (nreq) {
            res_release_pid(res_owner);
            for (portal_i = 0; portal_i < PORTAL_COUNT; portal_i++)
                portal_cfg_set(portal_i, saved_portal[portal_i]);
            for (w = USER_WIN_A; w <= GFX_WIN; w++)
                vmm_map_win(w, saved_tile[w - USER_WIN_A], saved_off[w - USER_WIN_A]);
        }
        g_cur_argc = prev_argc;
        g_cur_argv = prev_argv;
        if (out_rc) *out_rc = rc;
        return 0;
    }
    return -1;
}

static int mexe_slot_words(void) {
    if (g_hw.shram_words >= 0x1000000) return 0x100000; /*   1Mw (8 MB on 64b) per process! */
    if (g_hw.shram_words >= 0x800000)  return 0x20000;  /* 128Kw (1 MB on 64b) per process! */
    if (g_hw.shram_words >= 0x140000)  return 0x20000;  /* 128Kw executable slots */
    if (g_hw.shram_words >= 0x40000)   return 0x4000;   /*  16Kw on 256Kw SHRAM */
    return 0x2000;                                      /*   8Kw on 64Kw SHRAM */
}

int mexe_slot_sh_off(int slot) {
    /* >=16Mw SHRAM:   1Mw slots starting at 0x420000 (10 slots -> 0x420000..0xE20000)
     * >=8Mw SHRAM:    128Kw slots starting at 0x420000 (PCBs 0x10000, 1024*4Kw stacks 0x20000)
     * >=1.25Mw SHRAM:  64Kw slots starting at 0x120000 (PCBs 0x10000, stacks 0x20000)
     * 256Kw SHRAM:     16Kw slots starting at 0x14000  (PCBs 0x10000, 16*512w stacks 0x12000)
     * 64Kw SHRAM:       8Kw slots starting at 0x8000 */
    if (g_hw.shram_words >= 0x1000000) return 0x420000 + slot * 0x100000;
    if (g_hw.shram_words >= 0x800000)  return 0x420000 + slot * 0x20000;
    if (g_hw.shram_words >= 0x140000)  return 0x120000 + slot * 0x20000;
    if (g_hw.shram_words >= 0x40000)   return 0x14000  + slot * 0x4000;
    return 0x8000 + slot * 0x2000;
}

static int mexe_max_slots(void) {
    if (g_hw.shram_words >= 0x1000000) {
        return (9 < MEX2_MAX_SLOTS) ? 9 : MEX2_MAX_SLOTS;
    }
    if (g_hw.shram_words >= 0x800000) {
        int m = (g_hw.shram_words - 0x420000 - 0x40000) >> 17;
        return (m < MEX2_MAX_SLOTS) ? m : MEX2_MAX_SLOTS;
    }
    if (g_hw.shram_words >= 0x140000) {
        /* Reserve top 256Kw for VMM user banks */
        int avail = g_hw.shram_words - 0x120000 - 0x40000;
        int m = (avail > 0) ? (avail >> 17) : 0;
        return (m < MEX2_MAX_SLOTS) ? m : MEX2_MAX_SLOTS;
    }
    if (g_hw.shram_words >= 0x40000) {
        int m = (g_hw.shram_words - 0x18000 - 0x14000) >> 14;
        return (m < MEX2_MAX_SLOTS) ? m : MEX2_MAX_SLOTS;
    }
    return 0; /* Compact SHRAM reserves 0x8000..0xEFFF for user banks. */
}

void ksys_set_argv(int argc, char **argv) {
    g_cur_argc = argc;
    g_cur_argv = argv;
}

int mexe_load_slot(int ino, int slot, int *out_entry) {
    if (ino <= 0 || !g_inodes[ino].used || g_inodes[ino].type != FT_BIN) return -1;
    if (g_inodes[ino].entry_fn != 0) return -1;
    if (slot < 0 || slot >= MEX2_MAX_SLOTS) return -1;
    int hdr[MEXE_HDR_WORDS];
    if (g_inodes[ino].size < MEXE_HDR_WORDS || mfs_read_at(ino, 0, hdr, MEXE_HDR_WORDS) != MEXE_HDR_WORDS) return -1;
    if (hdr[0] != MEXE_MAGIC_SH) return -1;
    int want_arch = hw_is_64bit() ? 64 : 32;
    if (hdr[1] != want_arch) return -1;
    int entry_off = hdr[2];
    int nwords    = hdr[3];
    int slot_cap  = mexe_slot_words();
    int max_s     = mexe_max_slots();
    if (slot >= max_s || nwords <= 0 || nwords > slot_cap) return -1;

    int prev_tile = g_win_tile[USER_WIN_A];
    int prev_off  = g_win_off[USER_WIN_A];
    int sh_off    = mexe_slot_sh_off(slot);
    vmm_map_win(USER_WIN_A, TILE_SHRAM, sh_off);
    int off = 0;
    while (off < nwords) {
        int chunk = (nwords - off < 64) ? (nwords - off) : 64;
        if (mfs_read_at(ino, MEXE_HDR_WORDS + off, g_mexe_io_tmp, chunk) != chunk) {
            vmm_map_win(USER_WIN_A, prev_tile, prev_off);
            return -1;
        }
        int k;
        for (k = 0; k < chunk; k++) poke(MEXE_SHRAM_BASE + off + k, g_mexe_io_tmp[k]);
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
    vmm_map_win(USER_WIN_A, prev_tile, prev_off);
    g_mex2_pid[slot] = g_next_mex2_pid++;
    mfs_ino_get_name(ino, &g_mex2_name[slot * 16]);
    if (slot + 1 > g_mex2_depth) g_mex2_depth = slot + 1;
    if (out_entry) *out_entry = MEXE_SHRAM_BASE + entry_off;
    return 0;
}

void mexe_free_slot(int slot) {
    if (slot < 0 || slot >= MEX2_MAX_SLOTS) return;
    g_mex2_pid[slot] = 0;
    g_mex2_name[slot * 16] = 0;
    while (g_mex2_depth > 0 && g_mex2_pid[g_mex2_depth - 1] == 0) g_mex2_depth--;
}

int mexe_exec(int ino, int *out_rc) {
    return mexe_exec_argv(ino, 0, (char **)0, out_rc);
}
