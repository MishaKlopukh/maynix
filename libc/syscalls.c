/* ============================================================================
 * MAYNIX Userspace Standard C Library (libc/syscalls.c)
 *   All userspace I/O, filesystem, and system operations go through the
 *   MAYNIX Kernel Syscall ABI at SHRAM 0x10011 — zero kernel internals!
 * ============================================================================ */

#include "../include/libc/unistd.h"
#include "../include/libc/stdio.h"
#include "../include/libc/stdlib.h"
#include "../include/libc/string.h"

int u_syscall(int num, int a0, int a1, int a2) {
    /* Invoke kernel ksys_dispatch(num, a0, a1, a2) via ABI vector 0x10011 */
    asm("    PUSH #FP+5");
    asm("    PUSH #FP+4");
    asm("    PUSH #FP+3");
    asm("    PUSH #FP+2");
    asm("    #0x10011 ~> IP");
    asm("    SP+4 ~> SP");
    asm("    #FP ~> SP");
    asm("    POP FP");
    asm("    POP RP");
    asm("    RET");
    return num + a0 + a1 + a2; /* unreachable */
}

int u_open(const char *path, int flags) { return u_syscall(SYS_OPEN, (int)path, flags, 0); }
int u_close(int fd)                     { return u_syscall(SYS_CLOSE, fd, 0, 0); }
int u_read(int fd, char *buf, int len)  { return u_syscall(SYS_READ, fd, (int)buf, len); }
int u_write(int fd, const char *buf, int len) { return u_syscall(SYS_WRITE, fd, (int)buf, len); }
int u_unlink(const char *path)          { return u_syscall(SYS_UNLINK, (int)path, 0, 0); }
int u_mkdir(const char *path)           { return u_syscall(SYS_MKDIR, (int)path, 0, 0); }
int u_chdir(const char *path)           { return u_syscall(SYS_CHDIR, (int)path, 0, 0); }
int u_rename(const char *o, const char *n) { return u_syscall(SYS_RENAME, (int)o, (int)n, 0); }
int u_stat(const char *path, mstat_t *st)  { return u_syscall(SYS_STAT, (int)path, (int)st, 0); }
int u_readdir(const char *dir, int idx, char *name_out, mstat_t *st_out) {
    int pack = ((int)dir);
    if (st_out) {
        int r = u_syscall(SYS_READDIR, pack, idx, (int)name_out);
        if (r >= 0) {
            st_out->type = r & 7;
            st_out->size = (r >> 3) & 0xFFFF;
            st_out->ino  = (r >> 19) & 0xFFF;
        }
        return r;
    }
    return u_syscall(SYS_READDIR, pack, idx, (int)name_out);
}
int u_getcwd(char *buf, int cap)        { return u_syscall(SYS_GETCWD, (int)buf, cap, 0); }
int u_getpid(void)                      { return u_syscall(SYS_GETPID, 0, 0, 0); }
int u_ticks(void)                       { return u_syscall(SYS_TICKS, 0, 0, 0); }
int u_sync(void)                        { return u_syscall(SYS_SYNC, 0, 0, 0); }
int u_bank_alloc(void)                  { return u_syscall(SYS_BANK_ALLOC, 0, 0, 0); }
int u_bank_free(int b)                  { return u_syscall(SYS_BANK_FREE, b, 0, 0); }
int u_bank_map(int slot, int b)         { return u_syscall(SYS_BANK_MAP, slot, b, 0); }
int u_sdiv(int a, int b)                { return u_syscall(SYS_SDIV, a, b, 0); }
int u_smod(int a, int b)                { return u_syscall(SYS_SMOD, a, b, 0); }
int u_argc(void)                        { return u_syscall(SYS_ARGC, 0, 0, 0); }
char *u_argv(int i)                     { return (char *)u_syscall(SYS_ARGV, i, 0, 0); }

void u_putc(int c)         { u_syscall(SYS_PUTC, c, 0, 0); }
void u_puts(const char *s) { u_syscall(SYS_PUTS, (int)s, 0, 0); }
void u_putint(int n)       { u_syscall(SYS_PUTINT, n, 0, 0); }
int  u_getc(void)          { return u_syscall(SYS_GETC, 0, 0, 0); }

void u_puthex(int v, int nibs) {
    int i;
    for (i = nibs - 1; i >= 0; i--) {
        int d = (v >> (i * 4)) & 15;
        u_putc((d < 10) ? ('0' + d) : ('a' + d - 10));
    }
}

int u_printf(const char *fmt, ...) {
    int *ap = (int *)&fmt + 1;
    int fi = 0, ai = 0, count = 0;
    while (fmt[fi]) {
        if (fmt[fi] != '%') { u_putc(fmt[fi++]); count++; continue; }
        fi++;
        if (fmt[fi] == '%') { u_putc('%'); fi++; count++; }
        else if (fmt[fi] == 'c') { u_putc(ap[ai++]); fi++; count++; }
        else if (fmt[fi] == 's') {
            const char *s = (const char *)ap[ai++];
            if (!s) s = "(null)";
            u_puts(s); fi++;
        } else if (fmt[fi] == 'd') {
            u_putint(ap[ai++]); fi++;
        } else if (fmt[fi] == 'x') {
            u_puthex(ap[ai++], 4); fi++;
        } else if (fmt[fi]) {
            u_putc(fmt[fi++]);
        }
    }
    return count;
}

int u_read_file(const char *path, char *buf, int cap) {
    int fd = u_open(path, O_RDONLY);
    if (fd < 0) return -1;
    int n = u_read(fd, buf, cap - 1);
    u_close(fd);
    if (n < 0) return -1;
    buf[n] = 0;
    return n;
}

int u_write_file(const char *path, const char *buf, int len) {
    int fd = u_open(path, O_WRONLY | O_CREAT | O_TRUNC);
    if (fd < 0) return -1;
    int n = u_write(fd, buf, len);
    u_close(fd);
    return n;
}

int u_atoi(const char *s) {
    return k_atoi(s);
}

int u_abs(int x) {
    return (x < 0) ? -x : x;
}

int u_min(int a, int b) { return (a < b) ? a : b; }
int u_max(int a, int b) { return (a > b) ? a : b; }

int u_lseek(int fd, int off, int whence) { return u_syscall(SYS_LSEEK, fd, off, whence); }
int u_dup(int oldfd)                     { return u_syscall(SYS_DUP, oldfd, 0, 0); }
int u_dup2(int oldfd, int newfd)         { return u_syscall(SYS_DUP2, oldfd, newfd, 0); }
int u_pipe(int *fds)                     { return u_syscall(SYS_PIPE, (int)fds, 0, 0); }
int u_hwinfo(hwinfo_t *info)             { return u_syscall(SYS_SYSINFO, (int)info, 0, 0); }
int u_res_req(int kind)                  { return u_syscall(SYS_RES_REQ, kind, 0, 0); }
void u_res_rel(int kind, int unit_idx)   { u_syscall(SYS_RES_REL, kind, unit_idx, 0); }

void u_sleep_cyc(int cycles) {
    int t0 = u_ticks();
    while ((u_ticks() - t0) < cycles) {}
}

int u_strtol(const char *s, int base) {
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

void u_itoa(int val, char *buf, int base) {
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
void u_srand(int seed) { g_u_rng = (seed == 0) ? 1234567 : seed; }
int  u_rand(void) {
    g_u_rng = (g_u_rng * 1103515245 + 12345) & 0x7FFFFFFF;
    return (g_u_rng >> 8) & 0x7FFF;
}

/* Userspace coalescing first-fit heap backed by a dedicated SHRAM bank (4096w) */
static int g_uheap_bank = -1;
static int g_uheap_base = 0;

static int uheap_ensure(void) {
    if (g_uheap_bank >= 0) return 0;
    int b = u_bank_alloc();
    if (b < 0) return -1;
    int base = u_bank_map(1, b); /* USER_WIN_B = 0x70000 */
    if (base == 0) { u_bank_free(b); return -1; }
    g_uheap_bank = b;
    g_uheap_base = base;
    int *p = (int *)base;
    p[0] = 4096; /* total words */
    p[1] = 1;    /* free */
    return 0;
}

void *u_malloc(int words) {
    if (words <= 0) words = 1;
    if (uheap_ensure() < 0) return (void *)0;
    int need = words + 2;
    int p = g_uheap_base, end = g_uheap_base + 4096;
    while (p < end) {
        int *h = (int *)p;
        int bsz = h[0], bfr = h[1];
        if (bsz <= 0) break;
        if (bfr && bsz >= need) {
            if (bsz >= need + 4) {
                h[0] = need; h[1] = 0;
                int *nh = (int *)(p + need);
                nh[0] = bsz - need; nh[1] = 1;
            } else {
                h[1] = 0;
            }
            return (void *)(p + 2);
        }
        p += bsz;
    }
    return (void *)0;
}

void *u_calloc(int count, int words) {
    int tot = count * words;
    void *ptr = u_malloc(tot);
    if (ptr) k_memset(ptr, 0, tot);
    return ptr;
}

void u_free(void *ptr) {
    if (!ptr || g_uheap_bank < 0) return;
    int hdr = (int)ptr - 2;
    int end = g_uheap_base + 4096;
    if (hdr < g_uheap_base || hdr >= end) return;
    ((int *)hdr)[1] = 1;
    int p = g_uheap_base;
    while (p < end) {
        int *h = (int *)p;
        int bsz = h[0];
        if (bsz <= 0) break;
        if (h[1]) {
            int nxt = p + bsz;
            while (nxt < end && ((int *)nxt)[0] > 0 && ((int *)nxt)[1]) {
                bsz += ((int *)nxt)[0];
                h[0] = bsz;
                nxt = p + bsz;
            }
        }
        p += bsz;
    }
}

int u_snprintf(char *buf, int cap, const char *fmt, ...) {
    if (!buf || cap <= 0) return 0;
    int *ap = (int *)&fmt;
    int ai = 1, i = 0, pos = 0;
    while (fmt[i] && pos < cap - 1) {
        if (fmt[i] == '%' && fmt[i + 1]) {
            i++;
            if (fmt[i] == 'd') {
                char num[20];
                u_itoa(ap[ai++], num, 10);
                int k = 0;
                while (num[k] && pos < cap - 1) buf[pos++] = num[k++];
            } else if (fmt[i] == 'x') {
                char num[20];
                u_itoa(ap[ai++], num, 16);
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
