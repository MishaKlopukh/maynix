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
