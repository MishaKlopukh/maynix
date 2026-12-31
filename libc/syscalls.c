/* ============================================================================
 * MAYNIX Userspace Standard C Library (libc/syscalls.c)
 *   Standard POSIX / C89 userspace wrappers routed through the MAYNIX Kernel
 *   Syscall ABI at SHRAM 0x10011 — zero kernel internals!
 * ============================================================================ */

#include "../include/libc/unistd.h"
#include "../include/libc/stdio.h"
#include "../include/libc/stdlib.h"
#include "../include/libc/string.h"
#include "../include/libc/net.h"

int syscall(int num, int a0, int a1, int a2) {
    /* Invoke kernel ksys_dispatch(num, a0, a1, a2) via SHRAM ABI vector */
    asm("    PUSH #FP+5");
    asm("    PUSH #FP+4");
    asm("    PUSH #FP+3");
    asm("    PUSH #FP+2");
#ifdef __MAYN64__
    asm("    #0x1000000000011 ~> IP");
#else
    asm("    #0x100011 ~> IP");
#endif
    asm("    SP+4 ~> SP");
    asm("    #FP ~> SP");
    asm("    POP FP");
    asm("    POP RP");
    asm("    RET");
    return num + a0 + a1 + a2; /* unreachable */
}

int open(const char *path, int flags)           { return syscall(SYS_OPEN, (int)path, flags, 0); }
int close(int fd)                               { return syscall(SYS_CLOSE, fd, 0, 0); }
int read(int fd, char *buf, int len)             { return syscall(SYS_READ, fd, (int)buf, len); }
int write(int fd, const char *buf, int len)     { return syscall(SYS_WRITE, fd, (int)buf, len); }
int lseek(int fd, int off, int whence)          { return syscall(SYS_LSEEK, fd, off, whence); }
int dup(int oldfd)                              { return syscall(SYS_DUP, oldfd, 0, 0); }
int dup2(int oldfd, int newfd)                  { return syscall(SYS_DUP2, oldfd, newfd, 0); }
int pipe(int *fds)                              { return syscall(SYS_PIPE, (int)fds, 0, 0); }
int unlink(const char *path)                    { return syscall(SYS_UNLINK, (int)path, 0, 0); }
int mkdir(const char *path)                     { return syscall(SYS_MKDIR, (int)path, 0, 0); }
int chdir(const char *path)                     { return syscall(SYS_CHDIR, (int)path, 0, 0); }
int rename(const char *o, const char *n)        { return syscall(SYS_RENAME, (int)o, (int)n, 0); }
int stat(const char *path, mstat_t *st)         { return syscall(SYS_STAT, (int)path, (int)st, 0); }
int lstat(const char *path, mstat_t *st)        { return syscall(SYS_LSTAT, (int)path, (int)st, 0); }
int symlink(const char *target, const char *linkpath) {
    return syscall(SYS_SYMLINK, (int)target, (int)linkpath, 0);
}
int readlink(const char *path, char *buf, int cap) {
    return syscall(SYS_READLINK, (int)path, (int)buf, cap);
}
int chmod(const char *path, int mode)           { return syscall(SYS_CHMOD, (int)path, mode, 0); }
int chown(const char *path, int uid, int gid)   { return syscall(SYS_CHOWN, (int)path, uid, gid); }
int ftruncate(int fd, int length)               { return syscall(SYS_FTRUNCATE, fd, length, 0); }
int mkfifo(const char *path)                    { return syscall(SYS_MKFIFO, (int)path, 0, 0); }
int fsctl(int op, int a1, int a2)               { return syscall(SYS_FSCTL, op, a1, a2); }
int sched_yield(void)                           { return syscall(SYS_YIELD, 0, 0, 0); }
int setpriority(int pid, int prio)              { return syscall(SYS_NICE, pid, prio, 0); }
int signal(int sig, int handler)                { return syscall(SYS_SIGNAL, sig, handler, 0); }
int sigprocmask(int how, int mask)              { return syscall(SYS_SIGMASK, how, mask, 0); }
int shm_open(int key)                           { return syscall(SYS_SHM, SHM_OP_OPEN, key, 0); }
int shm_attach(int shm_id, int slot)            { return syscall(SYS_SHM, SHM_OP_ATTACH, shm_id, slot); }
int shm_detach(int shm_id)                      { return syscall(SYS_SHM, SHM_OP_DETACH, shm_id, 0); }
int shm_unlink(int key)                         { return syscall(SYS_SHM, SHM_OP_UNLINK, key, 0); }
int readdir_at(const char *dir, int idx, char *name_out, mstat_t *st_out) {
    int pack = ((int)dir);
    if (st_out) {
        int r = syscall(SYS_READDIR, pack, idx, (int)name_out);
        if (r >= 0) {
            st_out->type = r & 7;
            st_out->size = (r >> 3) & 0xFFFF;
            st_out->ino  = (r >> 19) & 0xFFF;
        }
        return r;
    }
    return syscall(SYS_READDIR, pack, idx, (int)name_out);
}
int getcwd(char *buf, int cap)                  { return syscall(SYS_GETCWD, (int)buf, cap, 0); }
int getpid(void)                                { return syscall(SYS_GETPID, 0, 0, 0); }
int getuid(void)                                { return syscall(SYS_GETUID, 0, 0, 0); }
int setuid(int uid)                             { return syscall(SYS_SETUID, uid, 0, 0); }
int getgid(void)                                { return syscall(SYS_GETGID, 0, 0, 0); }
int setgid(int gid)                             { return syscall(SYS_SETGID, gid, 0, 0); }
int sync(void)                                  { return syscall(SYS_SYNC, 0, 0, 0); }
int spawn(const char *p, char **av, int fl)     { return syscall(SYS_SPAWN, (int)p, (int)av, fl); }
int waitpid(int pid, int *st, int opt)          { return syscall(SYS_WAITPID, pid, (int)st, opt); }
int kill(int pid, int sig)                      { return syscall(SYS_KILL, pid, sig, 0); }
int proc_info(int idx, procinfo_t *out)         { return syscall(SYS_PROC_INFO, idx, (int)out, 0); }
int sys_halt(void)                              { return syscall(SYS_HALT, 0, 0, 0); }
int mount_fs(void)                              { return syscall(SYS_MOUNT, 0, 0, 0); }
int isatty(int fd)                              { return syscall(SYS_ISATTY, fd, 0, 0); }
int tty_ctl(int op, int arg)                    { return syscall(SYS_TTY_CTL, op, arg, 0); }
int openpty(int *fds)                           { return syscall(SYS_PTY, PTY_OP_OPEN, (int)fds, 0); }
int pty_set_size(int fd, int cols, int rows) {
    return syscall(SYS_PTY, PTY_OP_SET_SZ, fd, ((rows & 0xFFFF) << 16) | (cols & 0xFFFF));
}
int pty_get_size(int fd)                        { return syscall(SYS_PTY, PTY_OP_GET_SZ, fd, 0); }
int pty_avail(int fd)                           { return syscall(SYS_PTY, PTY_OP_AVAIL, fd, 0); }
int pty_eof(int fd)                             { return syscall(SYS_PTY, PTY_OP_EOF, fd, 0); }
void exit(int code)                             { syscall(SYS_EXIT, code, 0, 0); }
int hwinfo(hwinfo_t *info)                      { return syscall(SYS_SYSINFO, (int)info, 0, 0); }
int bank_alloc(void)                            { return syscall(SYS_BANK_ALLOC, 0, 0, 0); }
int bank_free(int b)                            { return syscall(SYS_BANK_FREE, b, 0, 0); }
int bank_map(int slot, int b)                   { return syscall(SYS_BANK_MAP, slot, b, 0); }
int res_req(int kind)                           { return syscall(SYS_RES_REQ, kind, 0, 0); }
void res_rel(int kind, int unit_idx)            { syscall(SYS_RES_REL, kind, unit_idx, 0); }
int kstat(int op, int a1, int a2)               { return syscall(SYS_KSTAT, op, a1, a2); }
int dma_bank_fill(int bank_id, int words, int val) {
    return syscall(SYS_DMA, DMA_OP_BANK_FILL, ((bank_id & 0xFFFF) << 16) | (words & 0xFFFF), val);
}
int dma_bank_copy(int src_bank, int dst_bank, int words) {
    return syscall(SYS_DMA, DMA_OP_BANK_COPY, ((dst_bank & 0xFFFF) << 16) | (words & 0xFFFF), src_bank);
}
int fpu_op(int op, int a, int b)                { return syscall(SYS_FPU, op, a, b); }
int thread_spawn(const char *name, int entry_addr) {
    return syscall(SYS_THREAD, THREAD_OP_SPAWN, (int)name, entry_addr);
}
int thread_run(int period, int *stats_out) {
    return syscall(SYS_THREAD, THREAD_OP_RUN, period, (int)stats_out);
}
int smp_job_spawn(void *req)                    { return syscall(SYS_SMP_JOB, SMP_JOB_SPAWN, (int)req, 0); }
int smp_job_wait(int slot, int *out_rc_cid)     { return syscall(SYS_SMP_JOB, SMP_JOB_WAIT, slot, (int)out_rc_cid); }
char *getenv(const char *name)                  { return (char *)syscall(SYS_GETENV, (int)name, 0, 0); }
int setenv(const char *n, const char *v, int o) { return syscall(SYS_SETENV, (int)n, (int)v, o); }
int unsetenv(const char *name)                  { return syscall(SYS_UNSETENV, (int)name, 0, 0); }
int env_at(int idx, char *buf, int cap)         { return syscall(SYS_ENV_AT, idx, (int)buf, cap); }

int u_ticks(void)                               { return syscall(SYS_TICKS, 0, 0, 0); }
int u_sdiv(int a, int b)                        { return syscall(SYS_SDIV, a, b, 0); }
int u_smod(int a, int b)                        { return syscall(SYS_SMOD, a, b, 0); }
int u_argc(void)                                { return syscall(SYS_ARGC, 0, 0, 0); }
char *u_argv(int i)                             { return (char *)syscall(SYS_ARGV, i, 0, 0); }

int usleep(int cycles) {
    return syscall(SYS_SLEEP, cycles, 0, 0);
}

void putchar(int c)         { syscall(SYS_PUTC, c, 0, 0); }
void puts(const char *s)    { syscall(SYS_PUTS, (int)s, 0, 0); }
void u_putint(int n)        { syscall(SYS_PUTINT, n, 0, 0); }
int  getchar(void)          { return syscall(SYS_GETC, 0, 0, 0); }

void u_puthex(int v, int nibs) {
    int i;
    for (i = nibs - 1; i >= 0; i--) {
        int d = (v >> (i * 4)) & 15;
        putchar((d < 10) ? ('0' + d) : ('a' + d - 10));
    }
}

int printf(const char *fmt, ...) {
    int *ap = (int *)&fmt + 1;
    int fi = 0, ai = 0, count = 0;
    while (fmt[fi]) {
        if (fmt[fi] != '%') { putchar(fmt[fi++]); count++; continue; }
        fi++;
        if (fmt[fi] == '%') { putchar('%'); fi++; count++; }
        else if (fmt[fi] == 'c') { putchar(ap[ai++]); fi++; count++; }
        else if (fmt[fi] == 's') {
            const char *s = (const char *)ap[ai++];
            if (!s) s = "(null)";
            puts(s); fi++;
        } else if (fmt[fi] == 'd') {
            u_putint(ap[ai++]); fi++;
        } else if (fmt[fi] == 'x') {
            u_puthex(ap[ai++], 4); fi++;
        } else if (fmt[fi]) {
            putchar(fmt[fi++]);
        }
    }
    return count;
}

int u_read_file(const char *path, char *buf, int cap) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    int n = read(fd, buf, cap - 1);
    close(fd);
    if (n < 0) return -1;
    buf[n] = 0;
    return n;
}

int u_write_file(const char *path, const char *buf, int len) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC);
    if (fd < 0) return -1;
    int n = write(fd, buf, len);
    close(fd);
    return n;
}

int atoi(const char *s) {
    return k_atoi(s);
}

int abs(int x) {
    return (x < 0) ? -x : x;
}

int u_min(int a, int b) { return (a < b) ? a : b; }
int u_max(int a, int b) { return (a > b) ? a : b; }

int strtol(const char *s, int base) {
    int i = 0, sign = 1, val = 0;
    while (k_isspace(s[i])) i++;
    if (s[i] == '-') { sign = -1; i++; }
    else if (s[i] == '+') i++;
    if (base == 0) {
        if (s[i] == '0' && (s[i + 1] == 'x' || s[i + 1] == 'X')) { base = 16; i += 2; }
        else base = 10;
    } else if (base == 16 && s[i] == '0' && (s[i + 1] == 'x' || s[i + 1] == 'X')) {
        i += 2;
    }
    while (s[i]) {
        int c = s[i], d = -1;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        if (d < 0 || d >= base) break;
        val = val * base + d;
        i++;
    }
    return val * sign;
}

void itoa(int val, char *buf, int base) {
    if (base < 2 || base > 16) base = 10;
    int p = 0;
    if (val < 0 && base == 10) { buf[p++] = '-'; val = -val; }
    if (val == 0) { buf[p++] = '0'; buf[p] = 0; return; }
    char tmp[36];
    int n = 0;
    while (val > 0 && n < 35) {
        int d = u_smod(val, base);
        tmp[n++] = (d < 10) ? ('0' + d) : ('a' + d - 10);
        val = u_sdiv(val, base);
    }
    while (n > 0) buf[p++] = tmp[--n];
    buf[p] = 0;
}

static int g_u_rng = 1234567;
void srand(int seed) { g_u_rng = (seed == 0) ? 1234567 : seed; }
int  rand(void) {
    g_u_rng = (g_u_rng * 1103515245 + 12345) & 0x7FFFFFFF;
    return (g_u_rng >> 8) & 0x7FFF;
}

/* Userspace O(1) explicit free-list + boundary-tag coalescing heap:
 *   - Prefers in-slot MHEP descriptor written by kernel/syscall.c for MEX2.
 *   - Falls back to full-size SHRAM banks (64Kw MAYN64 / 16Kw MAYN32) with
 *     automatic contiguous multi-bank growth via bank_alloc().
 * Block layout (words): [0]=size (incl. header), [1]=flags (bit0=free, bit1=prev_free)
 * Free blocks store:    [2]=next_free, [3]=prev_free, [size-1]=size (footer)
 * Epilogue at g_uheap_end: [0]=0, [1]=prev_free bit (bit0=0). */
static int g_uheap_mode      = 0; /* 0=uninit, 1=MHEP in-slot, 2=bank-backed */
static int g_uheap_base      = 0;
static int g_uheap_end       = 0;
static int g_slot_base       = 0;
static int g_slot_end        = 0;
static int g_uheap_free_head = 0;
static int g_uheap_last_bank = -1;
static int g_uheap_bank_sz   = 0;

static void uheap_fl_insert(int p) {
    int *h = (int *)p;
    h[2] = g_uheap_free_head;
    h[3] = 0;
    if (g_uheap_free_head) ((int *)g_uheap_free_head)[3] = p;
    g_uheap_free_head = p;
}

static void uheap_fl_remove(int p) {
    int *h = (int *)p;
    int nx = h[2];
    int pv = h[3];
    if (pv) ((int *)pv)[2] = nx;
    else    g_uheap_free_head = nx;
    if (nx) ((int *)nx)[3] = pv;
}

static void uheap_init_region(int base, int raw_end) {
    int total = raw_end - base - 2;
    g_uheap_base = base;
    g_uheap_end  = base + total;
    g_uheap_free_head = 0;
    if (total >= 5) {
        int *h = (int *)base;
        h[0] = total;
        h[1] = 1;
        h[2] = 0;
        h[3] = 0;
        h[total - 1] = total;
        int *ep = (int *)g_uheap_end;
        ep[0] = 0;
        ep[1] = 2;
        g_uheap_free_head = base;
    } else {
        int *ep = (int *)g_uheap_end;
        ep[0] = 0;
        ep[1] = 0;
    }
}

static int uheap_bank_size(void) {
    hwinfo_t hi;
    if (hwinfo(&hi) == 0) {
        if (hi.shram_words >= 0x140000) {
            return (hi.arch_bits == 64) ? 65536 : 16384;
        }
        return 4096;
    }
#ifdef __MAYN64__
    return 65536;
#else
    return 16384;
#endif
}

static int uheap_ensure(void) {
    if (g_uheap_mode > 0) return 0;
#ifdef __MAYN64__
    int *mhdr = (int *)0x600000000003D;
#else
    int *mhdr = (int *)0x60003D;
#endif
    if (mhdr[1] == 0x4D484550) {
        int hbase = mhdr[0];
        int hend  = mhdr[2];
        int sp_probe = 0;
        int sp_addr = (int)&sp_probe;
        if (sp_addr >= hbase && sp_addr < hend) hend = sp_addr - 256;
        if (hend > hbase + 64) {
            g_uheap_mode = 1;
            uheap_init_region(hbase, hend);
            g_slot_base = hbase;
            g_slot_end  = g_uheap_end;
            return 0;
        }
    }
    int b = bank_alloc();
    if (b < 0) return -1;
    int base = bank_map(1, b); /* USER_WIN_B */
    if (base == 0) { bank_free(b); return -1; }
    int sz = uheap_bank_size();
    g_uheap_mode      = 2;
    g_uheap_last_bank = b;
    g_uheap_bank_sz   = sz;
    uheap_init_region(base, base + sz);
    return 0;
}

void free(void *ptr);

static int uheap_grow(void) {
    if (g_uheap_mode == 1) {
        int b = bank_alloc();
        if (b < 0) return -1;
        int base = bank_map(1, b); /* USER_WIN_B */
        if (base == 0) { bank_free(b); return -1; }
        int sz = uheap_bank_size();
        int total = sz - 2;
        if (total < 5) { bank_free(b); return -1; }
        g_uheap_mode      = 2;
        g_uheap_last_bank = b;
        g_uheap_bank_sz   = sz;
        g_uheap_base      = base;
        g_uheap_end       = base + total;
        int *h = (int *)base;
        h[0] = total;
        h[1] = 1;
        h[total - 1] = total;
        int *ep = (int *)g_uheap_end;
        ep[0] = 0;
        ep[1] = 2;
        uheap_fl_insert(base);
        return 0;
    }
    if (g_uheap_mode != 2 || g_uheap_bank_sz <= 0) return -1;
#ifndef __MAYN64__
    if ((g_uheap_end - g_uheap_base) + g_uheap_bank_sz + 2 > 0x100000) return -1;
#endif
    int b = bank_alloc();
    if (b < 0) return -1;
    if (b != g_uheap_last_bank + 1) {
        bank_free(b);
        return -1;
    }
    int p = g_uheap_end;
    int prev_fl = ((int *)p)[1] & 2;
    int add = g_uheap_bank_sz;
    g_uheap_last_bank = b;
    g_uheap_end = p + add;
    int *ep = (int *)g_uheap_end;
    ep[0] = 0;
    ep[1] = 0;
    int *h = (int *)p;
    h[0] = add;
    h[1] = prev_fl;
    free((void *)(p + 2));
    return 0;
}

void *malloc(int words) {
    if (words < 3) words = 3;
    if (uheap_ensure() < 0) return (void *)0;
    int need = words + 2;
    for (;;) {
        int p = g_uheap_free_head;
        while (p) {
            int *h = (int *)p;
            int bsz = h[0];
            if (bsz >= need) {
                int prev_fl = h[1] & 2;
                uheap_fl_remove(p);
                if (bsz >= need + 5) {
                    int r = p + need;
                    int rem = bsz - need;
                    h[0] = need;
                    h[1] = prev_fl;
                    int *rh = (int *)r;
                    rh[0] = rem;
                    rh[1] = 1;
                    rh[rem - 1] = rem;
                    uheap_fl_insert(r);
                } else {
                    h[1] = prev_fl;
                    int *nh = (int *)(p + bsz);
                    nh[1] = nh[1] & ~2;
                }
                return (void *)(p + 2);
            }
            p = h[2];
        }
        if (uheap_grow() == 0) continue;
        return (void *)0;
    }
}

void *calloc(int count, int words) {
    int tot = count * words;
    void *ptr = malloc(tot);
    if (ptr) memset(ptr, 0, tot);
    return ptr;
}

void *realloc(void *ptr, int new_words) {
    if (!ptr) return malloc(new_words);
    if (new_words <= 0) { free(ptr); return (void *)0; }
    int *h = (int *)ptr - 2;
    int old_words = h[0] - 2;
    if (old_words >= new_words) return ptr;
    void *np = malloc(new_words);
    if (!np) return (void *)0;
    memcpy(np, ptr, old_words);
    free(ptr);
    return np;
}

char *strdup(const char *s) {
    if (!s) return (char *)0;
    int n = strlen(s);
    char *p = (char *)malloc(n + 1);
    if (!p) return (char *)0;
    memcpy(p, s, n + 1);
    return p;
}

char *strndup(const char *s, int n) {
    if (!s) return (char *)0;
    int len = 0;
    while (len < n && s[len]) len++;
    char *p = (char *)malloc(len + 1);
    if (!p) return (char *)0;
    if (len > 0) memcpy(p, s, len);
    p[len] = 0;
    return p;
}

void free(void *ptr) {
    if (!ptr || g_uheap_mode == 0) return;
    int p = (int)ptr - 2;
    int rbase;
    if (p >= g_uheap_base && p < g_uheap_end) {
        rbase = g_uheap_base;
    } else if (g_slot_end > g_slot_base && p >= g_slot_base && p < g_slot_end) {
        rbase = g_slot_base;
    } else {
        return;
    }
    int *h = (int *)p;
    int fl = h[1];
    if (fl & 1) return;
    int bsz = h[0];
    if (bsz <= 0) return;
    int nxt = p + bsz;
    int *nh = (int *)nxt;
    if (nh[1] & 1) {
        uheap_fl_remove(nxt);
        bsz += nh[0];
    }
    if (fl & 2) {
        int pbsz = h[-1];
        int pv = p - pbsz;
        if (pv >= rbase) {
            uheap_fl_remove(pv);
            p = pv;
            h = (int *)p;
            bsz += pbsz;
            fl = h[1];
        }
    }
    h[0] = bsz;
    h[1] = (fl & 2) | 1;
    h[bsz - 1] = bsz;
    nh = (int *)(p + bsz);
    nh[1] = nh[1] | 2;
    uheap_fl_insert(p);
}

int dprintf(int fd, const char *fmt, ...) {
    if (fd < 0 || !fmt) return -1;
    char buf[256];
    int *ap = (int *)&fmt;
    int ai = 1, i = 0, pos = 0;
    while (fmt[i] && pos < 255) {
        if (fmt[i] == '%' && fmt[i + 1]) {
            i++;
            if (fmt[i] == 'd') {
                char num[20];
                itoa(ap[ai++], num, 10);
                int k = 0;
                while (num[k] && pos < 255) buf[pos++] = num[k++];
            } else if (fmt[i] == 'x') {
                char num[20];
                itoa(ap[ai++], num, 16);
                int k = 0;
                while (num[k] && pos < 255) buf[pos++] = num[k++];
            } else if (fmt[i] == 's') {
                const char *s = (const char *)ap[ai++];
                if (!s) s = "(null)";
                int k = 0;
                while (s[k] && pos < 255) buf[pos++] = s[k++];
            } else if (fmt[i] == 'c') {
                buf[pos++] = ap[ai++];
            } else {
                buf[pos++] = fmt[i];
            }
            i++;
        } else {
            buf[pos++] = fmt[i++];
        }
    }
    buf[pos] = 0;
    if (pos > 0) write(fd, buf, pos);
    return pos;
}

int snprintf(char *buf, int cap, const char *fmt, ...) {
    if (!buf || cap <= 0) return 0;
    int *ap = (int *)&fmt;
    int ai = 1, i = 0, pos = 0;
    while (fmt[i] && pos < cap - 1) {
        if (fmt[i] == '%' && fmt[i + 1]) {
            i++;
            if (fmt[i] == 'd') {
                char num[20];
                itoa(ap[ai++], num, 10);
                int k = 0;
                while (num[k] && pos < cap - 1) buf[pos++] = num[k++];
            } else if (fmt[i] == 'x') {
                char num[20];
                itoa(ap[ai++], num, 16);
                int k = 0;
                while (num[k] && pos < cap - 1) buf[pos++] = num[k++];
            } else if (fmt[i] == 's') {
                const char *s = (const char *)ap[ai++];
                if (!s) s = "(null)";
                int k = 0;
                while (s[k] && pos < cap - 1) buf[pos++] = s[k++];
            } else if (fmt[i] == 'c') {
                buf[pos++] = ap[ai++];
            } else {
                buf[pos++] = fmt[i];
            }
            i++;
        } else {
            buf[pos++] = fmt[i++];
        }
    }
    buf[pos] = 0;
    return pos;
}

int net_info(net_info_t *out) {
    return syscall(SYS_NET, NET_OP_INFO, (int)out, 0);
}

int net_set_cfg(int ip, int netmask, int gateway, int dns, int loopback) {
    int cfg[5];
    cfg[0] = ip;
    cfg[1] = netmask;
    cfg[2] = gateway;
    cfg[3] = dns;
    cfg[4] = loopback;
    return syscall(SYS_NET, NET_OP_SET_CFG, (int)cfg, 0);
}

int net_arp_list(net_arp_entry_t *out, int max_entries) {
    return syscall(SYS_NET, NET_OP_ARP_LIST, (int)out, max_entries);
}

int net_ping(int dst_ip, int seq, int timeout_polls) {
    int p = (seq & 0xFFFF) | ((timeout_polls & 0xFFFF) << 16);
    return syscall(SYS_NET, NET_OP_PING, dst_ip, p);
}

int net_resolve(const char *hostname, int *out_ip) {
    return syscall(SYS_NET, NET_OP_DNS, (int)hostname, (int)out_ip);
}

int net_poll(void) {
    return syscall(SYS_NET, NET_OP_POLL, 0, 0);
}

int m_sock_avail(int fd) {
    return syscall(SYS_NET, NET_OP_AVAIL, fd, 0);
}
int m_sock_cloexec(int fd) {
    return syscall(SYS_NET, NET_OP_CLOEXEC, fd, 0);
}

int getrandom(char *buf, int len) {
    return syscall(SYS_GETRANDOM, (int)buf, len, 0);
}

int m_socket(int type) {
    return syscall(SYS_NET, NET_OP_SOCKET, type, 0);
}

int m_bind(int fd, int port) {
    return syscall(SYS_NET, NET_OP_BIND, fd, port);
}

int m_listen(int fd) {
    return syscall(SYS_NET, NET_OP_LISTEN, fd, 0);
}

int m_accept(int fd, int *out_ip, int *out_port) {
    net_req_t rq;
    rq.fd = fd;
    rq.ip = 0;
    rq.port = 0;
    rq.buf = 0;
    rq.len = 0;
    rq.flags = 0;
    int r = syscall(SYS_NET, NET_OP_ACCEPT, (int)&rq, 0);
    if (r >= 0) {
        if (out_ip) *out_ip = rq.ip;
        if (out_port) *out_port = rq.port;
    }
    return r;
}

int m_connect(int fd, int dst_ip, int dst_port) {
    net_req_t rq;
    rq.fd = fd;
    rq.ip = dst_ip;
    rq.port = dst_port;
    rq.buf = 0;
    rq.len = 0;
    rq.flags = 0;
    return syscall(SYS_NET, NET_OP_CONNECT, (int)&rq, 0);
}

int m_sendto(int fd, const char *buf, int len, int dst_ip, int dst_port) {
    net_req_t rq;
    rq.fd = fd;
    rq.ip = dst_ip;
    rq.port = dst_port;
    rq.buf = (int)buf;
    rq.len = len;
    rq.flags = 0;
    return syscall(SYS_NET, NET_OP_SENDTO, (int)&rq, 0);
}

int m_recvfrom(int fd, char *buf, int max_len, int *out_ip, int *out_port, int nonblock) {
    net_req_t rq;
    rq.fd = fd;
    rq.ip = 0;
    rq.port = 0;
    rq.buf = (int)buf;
    rq.len = max_len;
    rq.flags = nonblock;
    int r = syscall(SYS_NET, NET_OP_RECVFROM, (int)&rq, 0);
    if (out_ip) *out_ip = rq.ip;
    if (out_port) *out_port = rq.port;
    return r;
}

int net_parse_ip(const char *s, int *out_ip) {
    int parts[4];
    int pi = 0, val = 0, has_d = 0, i = 0;
    if (!s || !out_ip) return 0;
    while (1) {
        char c = s[i];
        if (c >= '0' && c <= '9') {
            val = val * 10 + (c - '0');
            if (val > 255) return 0;
            has_d = 1;
        } else if (c == '.' || c == 0) {
            if (!has_d || pi >= 4) return 0;
            parts[pi++] = val;
            val = 0;
            has_d = 0;
            if (c == 0) break;
        } else {
            return 0;
        }
        i++;
    }
    if (pi != 4) return 0;
    *out_ip = (((parts[0] & 0xFF) << 24) | ((parts[1] & 0xFF) << 16) |
               ((parts[2] & 0xFF) << 8) | (parts[3] & 0xFF)) & 0xFFFFFFFF;
    return 1;
}

void net_fmt_ip(int ip, char *buf) {
    int a = (ip >> 24) & 0xFF;
    int b = (ip >> 16) & 0xFF;
    int c = (ip >> 8) & 0xFF;
    int d = ip & 0xFF;
    int pos = 0;
    char tmp[8];
    int nums[4];
    nums[0] = a; nums[1] = b; nums[2] = c; nums[3] = d;
    int k;
    for (k = 0; k < 4; k++) {
        if (k > 0) buf[pos++] = '.';
        itoa(nums[k], tmp, 10);
        int j = 0;
        while (tmp[j]) buf[pos++] = tmp[j++];
    }
    buf[pos] = 0;
}
