#include "syscall.h"
#include "io.h"
#include "proc.h"
#include "kmem.h"
#include "vmm.h"
#include "res.h"
#include "../drivers/math_hw.h"
#include "../toolchain/cc_api.h"

int g_exec_buf[MFS_DATA_CAP];

#define MAX_FDS 16
static int g_fd_used[MAX_FDS];
static int g_fd_ino[MAX_FDS];
static int g_fd_pos[MAX_FDS];
static int g_fd_flags[MAX_FDS];

static int    g_cur_argc;
static char **g_cur_argv;
static char   g_sys_src[MFS_DATA_CAP];

static int ksys_open(const char *path, int flags) {
    int ino = mfs_resolve(g_cwd, path);
    if (ino < 0 && (flags & O_CREAT)) {
        ino = mfs_create(g_cwd, path, FT_FILE);
    }
    if (ino < 0 || g_inodes[ino].type == FT_DIR) return -1;
    if ((flags & O_TRUNC) && g_inodes[ino].slot >= 0) {
        g_inodes[ino].size = 0;
    }
    int fd;
    for (fd = 3; fd < MAX_FDS; fd++) {
        if (!g_fd_used[fd]) {
            g_fd_used[fd]  = 1;
            g_fd_ino[fd]   = ino;
            g_fd_pos[fd]   = (flags & O_APPEND) ? g_inodes[ino].size : 0;
            g_fd_flags[fd] = flags;
            return fd;
        }
    }
    return -1;
}

static int ksys_read_fd(int fd, char *buf, int len) {
    if (fd == STDIN_FILENO) {
        int i;
        for (i = 0; i < len; i++) {
            int c = k_getc_in();
            if (c < 0) break;
            buf[i] = c;
        }
        return i;
    }
    if (fd < 3 || fd >= MAX_FDS || !g_fd_used[fd]) return -1;
    int ino = g_fd_ino[fd];
    if (g_inodes[ino].type == FT_DEV || g_inodes[ino].slot < 0) return 0;
    int *data = mfs_slot_ptr(g_inodes[ino].slot);
    int pos = g_fd_pos[fd];
    int sz  = g_inodes[ino].size;
    int i = 0;
    while (i < len && pos < sz) {
        buf[i++] = data[pos++];
    }
    g_fd_pos[fd] = pos;
    return i;
}

static int ksys_write_fd(int fd, const char *buf, int len) {
    if (fd == STDOUT_FILENO || fd == STDERR_FILENO) {
        int i;
        for (i = 0; i < len; i++) k_putc(buf[i]);
        return len;
    }
    if (fd < 3 || fd >= MAX_FDS || !g_fd_used[fd]) return -1;
    int ino = g_fd_ino[fd];
    if (g_inodes[ino].type == FT_DEV) return len;
    if (g_inodes[ino].slot < 0) return -1;
    int *data = mfs_slot_ptr(g_inodes[ino].slot);
    int pos = g_fd_pos[fd];
    int i = 0;
    while (i < len && pos < MFS_DATA_CAP) {
        data[pos++] = buf[i++];
    }
    g_fd_pos[fd] = pos;
    if (pos > g_inodes[ino].size) g_inodes[ino].size = pos;
    return i;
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
                if (name_out) k_strncpy(name_out, g_inodes[i].name, MFS_NAME_MAX);
                return (g_inodes[i].type & 7) | ((g_inodes[i].size & 0xFFFF) << 3) | ((i & 0xFFF) << 19);
            }
            seen++;
        }
    }
    return -1;
}

static int ksys_read_src_cstr(const char *path) {
    int ino = mfs_resolve(g_cwd, path);
    if (ino < 0 || g_inodes[ino].type != FT_FILE || g_inodes[ino].slot < 0) return -1;
    int *data = mfs_slot_ptr(g_inodes[ino].slot);
    int n = g_inodes[ino].size;
    if (n >= MFS_DATA_CAP) n = MFS_DATA_CAP - 1;
    int i;
    for (i = 0; i < n; i++) g_sys_src[i] = data[i];
    g_sys_src[n] = 0;
    return n;
}

int ksys_dispatch(int num, int a0, int a1, int a2) {
    if (num == SYS_PUTC)       { k_putc(a0); return 0; }
    if (num == SYS_PUTINT)     { k_putint(a0); return 0; }
    if (num == SYS_PUTS)       { k_puts((char *)a0); return 0; }
    if (num == SYS_GETC)       { return k_getc_in(); }
    if (num == SYS_OPEN)       { return ksys_open((const char *)a0, a1); }
    if (num == SYS_CLOSE)      { if (a0 >= 3 && a0 < MAX_FDS) g_fd_used[a0] = 0; return 0; }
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
    if (num == SYS_CC_RUN) {
        const char *src_p = (const char *)a0;
        const char *out_p = (const char *)a1;
        int opt = a2 & 3;
        int cflag = (a2 >> 4) & 1;
        if (ksys_read_src_cstr(src_p) < 0) return -2;
        int oino = mfs_create(g_cwd, out_p, cflag ? FT_FILE : FT_BIN);
        if (oino < 0) return -3;
        int w = cflag ? maynix_cc_compile_mobj(g_sys_src, oino, opt)
                      : maynix_cc_compile_obj(g_sys_src, oino, opt);
        if (w < 0) { mfs_unlink(g_cwd, out_p); return -1; }
        return w;
    }
    if (num == SYS_AS_RUN) {
        const char *src_p = (const char *)a0;
        const char *out_p = (const char *)a1;
        int cflag = a2 & 1;
        if (ksys_read_src_cstr(src_p) < 0) return -2;
        int oino = mfs_create(g_cwd, out_p, cflag ? FT_FILE : FT_BIN);
        if (oino < 0) return -3;
        int w = cflag ? maynix_as_assemble_mobj(g_sys_src, oino)
                      : maynix_as_assemble_obj(g_sys_src, oino);
        if (w < 0) { mfs_unlink(g_cwd, out_p); return -1; }
        return w;
    }
    if (num == SYS_LD_RUN) {
        char **in_paths = (char **)a0;
        int n_in = a1;
        const char *out_p = (const char *)a2;
        int inos[16];
        int i;
        if (n_in <= 0 || n_in > 16) return -1;
        for (i = 0; i < n_in; i++) {
            inos[i] = mfs_resolve(g_cwd, in_paths[i]);
            if (inos[i] < 0) return -2;
        }
        int oino = mfs_create(g_cwd, out_p, FT_BIN);
        if (oino < 0) return -3;
        int w = maynix_ld_link_mexe(inos, n_in, oino);
        if (w < 0) { mfs_unlink(g_cwd, out_p); return -1; }
        return w;
    }
    return -1;
}

void ksys_init(void) {
    int i;
    for (i = 0; i < MAX_FDS; i++) g_fd_used[i] = 0;
    vmm_map_win(SHRAM_WIN, TILE_SHRAM, 0);
    poke(MAYNIX_ABI_MAGIC_ADDR, MAYNIX_ABI_MAGIC);
    poke(MAYNIX_ABI_SYS_ADDR, fn_addr(ksys_dispatch));
    poke(MAYNIX_ABI_ARCH_ADDR, hw_is_64bit() ? 64 : 32);
}

int mexe_exec_argv(int ino, int argc, char **argv, int *out_rc) {
    if (ino <= 0 || !g_inodes[ino].used || g_inodes[ino].type != FT_BIN) return -1;
    int prev_argc = g_cur_argc;
    char **prev_argv = g_cur_argv;
    g_cur_argc = argc;
    g_cur_argv = argv;

    int rc = 0;
    if (g_inodes[ino].slot == -2 && g_inodes[ino].entry_fn != 0) {
        /* System /bin/* MEXT executable installed on MFS2 */
        rc = call_addr(g_inodes[ino].entry_fn);
        g_cur_argc = prev_argc;
        g_cur_argv = prev_argv;
        if (out_rc) *out_rc = rc;
        return 0;
    }
    if (g_inodes[ino].slot < 0) {
        g_cur_argc = prev_argc;
        g_cur_argv = prev_argv;
        return -1;
    }
    int *img = mfs_slot_ptr(g_inodes[ino].slot);
    if (g_inodes[ino].size < MEXE_HDR_WORDS || img[0] != MEXE_MAGIC) {
        k_puts("exec: bad MEXE magic\n");
        g_cur_argc = prev_argc;
        g_cur_argv = prev_argv;
        return -1;
    }
    int want_arch = hw_is_64bit() ? 64 : 32;
    if (img[1] != want_arch) {
        k_puts("exec: wrong architecture\n");
        g_cur_argc = prev_argc;
        g_cur_argv = prev_argv;
        return -1;
    }
    int entry_off = img[2];
    int nwords    = img[3];
    if (nwords <= 0 || nwords > MEXE_MAX_WORDS) {
        k_puts("exec: bad MEXE size\n");
        g_cur_argc = prev_argc;
        g_cur_argv = prev_argv;
        return -1;
    }
    int i;
    for (i = 0; i < nwords; i++) g_exec_buf[i] = img[MEXE_HDR_WORDS + i];
    int entry_addr = (int)(g_exec_buf + entry_off);
    rc = call_addr(entry_addr);
    g_cur_argc = prev_argc;
    g_cur_argv = prev_argv;
    if (out_rc) *out_rc = rc;
    return 0;
}

int mexe_exec(int ino, int *out_rc) {
    return mexe_exec_argv(ino, 0, (char **)0, out_rc);
}
