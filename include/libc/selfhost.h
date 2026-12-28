#ifndef MAYNIX_SELFHOST_LIBC_H
#define MAYNIX_SELFHOST_LIBC_H

/* ============================================================================
 * MAYNIX Self-Hosting Standard C Library Shim (`include/libc/selfhost.h`)
 *   Used when compiling MAYNIX's own full optimizing compiler (`maynix_cc.c`)
 *   and assembler (`maynix_as.c`) natively for MAYN64 / MAYN32!
 *
 *   Memory Layout on Worker/Compiler Core (64K LRAM + SHRAM Window 0):
 *     - LRAM 0x0040..0xDFFF : Compiler binary + globals
 *     - LRAM 0xE000..0xF800 : Compiler stack
 *     - SHRAM Window 0 (0x10000):
 *         0x10000..0x1000F : Compiler IPC control block:
 *                            [0]=magic(0x43434950 "CCIP"), [1]=status(0=ok,1=err),
 *                            [2]=opt_level, [3]=src_len, [4]=out_len
 *         0x10400..0x123FF : Input source buffer (8K chars)
 *         0x12400..0x17FFF : Output assembly buffer (23K chars)
 *         0x18000..0x1FEFF : Dynamic bump/free heap (32,512 words for AST & IR!)
 * ============================================================================ */

typedef int int64_t;
typedef int uint64_t;
typedef int size_t;
typedef int uint8_t;
typedef int uint32_t;

#define NULL 0
#define CC_IPC_MAGIC 0x43434950
#define AS_IPC_MAGIC 0x41534950
#define LD_IPC_MAGIC 0x4C444950
#ifdef __MAYN64__
#define CC_IPC_BASE  0x1000000008000
#define CC_SRC_BASE  0x1000000008010
#define CC_OUT_BASE  0x1000000030000
#else
#define CC_IPC_BASE  0x108000
#define CC_SRC_BASE  0x108010
#define CC_OUT_BASE  0x10A000
#endif
#ifndef CC_HEAP_BASE
#ifdef __MAYN64__
#define CC_HEAP_BASE 0x10000  /* Above SP=0xF000 on MAYN64 (256Kw LRAM) */
#else
#define CC_HEAP_BASE 0x8800   /* LRAM fallback for 64Kw RTL on MAYN32 */
#endif
#endif
#ifdef __MAYN64__
#define CC_HEAP_END  0x3E000  /* 184Kw (1.47 MB) heap on MAYN64 */
#else
#define CC_HEAP_END  0xE600   /* 23.8Kw LRAM fallback (below SP=0xF000) */
#endif

/* Coalescing first-fit allocator:
 *   - MAYN64: 184Kw in fast local RAM [0x10000..0x3E000] (above SP=0xF000)
 *   - MAYN32: 64Kw (256 KB) in SHRAM [0x130000..0x13FFFF] when SHRAM >= 256Kw
 *             (leaving 0x8800..0xF000 = 26.6Kw pure stack!), with automatic
 *             LRAM fallback [0x8800..0xE600] on 64Kw RTL.
 * Block header (2 words at p-2): [0]=size (words incl. header), [1]=free (1/0) */
int g_sh_heap_init;
int g_sh_heap_base;
int g_sh_heap_end;
int g_sh_free_head;

static void sh_fl_insert(int p) {
    poke(p + 2, g_sh_free_head);
    poke(p + 3, 0);
    if (g_sh_free_head) poke(g_sh_free_head + 3, p);
    g_sh_free_head = p;
}

static void sh_fl_remove(int p) {
    int nx = peek(p + 2);
    int pv = peek(p + 3);
    if (pv) poke(pv + 2, nx);
    else    g_sh_free_head = nx;
    if (nx) poke(nx + 3, pv);
}

static void sh_heap_reset(void) {
    if (!g_sh_heap_base) {
        g_sh_heap_base = CC_HEAP_BASE;
        g_sh_heap_end  = CC_HEAP_END;
    }
    int total = g_sh_heap_end - g_sh_heap_base;
    g_sh_free_head = 0;
    if (total >= 5) {
        poke(g_sh_heap_base + 0, total);
        poke(g_sh_heap_base + 1, 1);
        poke(g_sh_heap_base + 2, 0);
        poke(g_sh_heap_base + 3, 0);
        poke(g_sh_heap_base + total - 1, total);
        g_sh_free_head = g_sh_heap_base;
    }
    g_sh_heap_init = 1;
}

#ifdef __MAYN_MEX2__
static int sh_sys3(int num, int a0, int a1, int a2) {
    asm("    PUSH #FP+5");
    asm("    PUSH #FP+4");
    asm("    PUSH #FP+3");
    asm("    PUSH #FP+2");
    asm("    _sh_s3_ret ~> RP");
#ifdef __MAYN64__
    asm("    #0x1000000000011 ~> IP");
#else
    asm("    #0x100011 ~> IP");
#endif
    asm("_sh_s3_ret:");
    asm("    SP+4 ~> SP");
    asm("    #FP ~> SP");
    asm("    POP FP");
    asm("    POP RP");
    asm("    RET");
    return num + a0 + a1 + a2;
}
#endif

static void sh_libc_init(void) {
#ifdef __MAYN_MEX2__
    int sp_probe = 0;
#ifdef __MAYN64__
    if (peek(0x600000000003E) == 0x4D484550) {
        g_sh_heap_base = peek(0x600000000003D);
        g_sh_heap_end  = peek(0x600000000003F);
        if ((int)&sp_probe >= 0x7000000000000 && g_sh_heap_end > 0x7000000000000) g_sh_heap_end = 0x7000000000000;
    } else {
        g_sh_heap_base = 0x6000000010000;
        g_sh_heap_end  = 0x6000000020000;
    }
#else
    if (peek(0x60003E) == 0x4D484550) {
        g_sh_heap_base = peek(0x60003D);
        g_sh_heap_end  = peek(0x60003F);
        if ((int)&sp_probe >= 0x700000 && g_sh_heap_end > 0x700000) g_sh_heap_end = 0x700000;
    } else {
        g_sh_heap_base = 0x60C000;
        g_sh_heap_end  = 0x610000;
    }
#endif
#else
    mux_map(0, 0x100, 0); /* Map SHRAM onto Window 0 */
    g_sh_heap_base = CC_HEAP_BASE;
    g_sh_heap_end  = CC_HEAP_END;
#ifndef __MAYN64__
    /* Enumerate System Control (Tile 0x380) on Window 2 (0x300000) for SHRAM size */
    mux_map(2, 0x380, 0);
    if (peek(0x300000) == 0x4D535953) {
        int n = peek(0x300003);
        int i;
        for (i = 0; i < n; i++) {
            int b = 0x301000 + i * 8;
            if (peek(b + 0) == 2 && peek(b + 4) >= 0x40000) {
                g_sh_heap_base = 0x130000; /* SHRAM offset 0x30000 */
                g_sh_heap_end  = 0x140000; /* 64Kw (256 KB) heap! */
                break;
            }
        }
    }
#endif
#endif
    sh_heap_reset();
}

static void *malloc(size_t n) {
    if (!g_sh_heap_init) sh_heap_reset();
    int need = ((int)n < 3 ? 3 : (int)n) + 2;
    int p = g_sh_free_head;
    while (p) {
        int bsz = peek(p);
        if (bsz >= need) {
            int prev_fl = peek(p + 1) & 2;
            sh_fl_remove(p);
            if (bsz >= need + 5) {
                int r = p + need;
                int rem = bsz - need;
                poke(p, need);
                poke(p + 1, prev_fl);
                poke(r, rem);
                poke(r + 1, 1);
                poke(r + rem - 1, rem);
                sh_fl_insert(r);
            } else {
                poke(p + 1, prev_fl);
                int nxt = p + bsz;
                if (nxt < g_sh_heap_end) poke(nxt + 1, peek(nxt + 1) & ~2);
            }
            return (void *)(p + 2);
        }
        p = peek(p + 2);
    }
    return (void *)0;
}

static void free(void *ptr) {
    if (!ptr) return;
    int p = (int)ptr - 2;
    if (p < g_sh_heap_base || p >= g_sh_heap_end) return;
    int fl = peek(p + 1);
    if (fl & 1) return;
    int bsz = peek(p);
    int nxt = p + bsz;
    if (nxt < g_sh_heap_end && (peek(nxt + 1) & 1)) {
        sh_fl_remove(nxt);
        bsz += peek(nxt);
    }
    if (fl & 2) {
        int pbsz = peek(p - 1);
        int pv = p - pbsz;
        if (pv >= g_sh_heap_base) {
            sh_fl_remove(pv);
            p = pv;
            bsz += pbsz;
            fl = peek(p + 1);
        }
    }
    poke(p, bsz);
    poke(p + 1, (fl & 2) | 1);
    poke(p + bsz - 1, bsz);
    nxt = p + bsz;
    if (nxt < g_sh_heap_end) poke(nxt + 1, peek(nxt + 1) | 2);
    sh_fl_insert(p);
}

static void *calloc(size_t cnt, size_t sz) {
    int total = cnt * sz;
    int *p = (int *)malloc(total);
    if (!p) return (void *)0;
    int i;
    for (i = 0; i < total; i++) p[i] = 0;
    return (void *)p;
}

static void *realloc(void *oldp, size_t n) {
    if (!oldp) return malloc(n);
    int p = (int)oldp - 2;
    int old_bsz = peek(p);
    int need = ((int)n < 3 ? 3 : (int)n) + 2;
    if (need <= old_bsz) return oldp;
    int nxt = p + old_bsz;
    if (nxt < g_sh_heap_end && (peek(nxt + 1) & 1) && old_bsz + peek(nxt) >= need) {
        int combined = old_bsz + peek(nxt);
        int prev_fl = peek(p + 1) & 2;
        sh_fl_remove(nxt);
        if (combined >= need + 5) {
            int r = p + need;
            int rem = combined - need;
            poke(p, need);
            poke(p + 1, prev_fl);
            poke(r, rem);
            poke(r + 1, 1);
            poke(r + rem - 1, rem);
            sh_fl_insert(r);
        } else {
            poke(p, combined);
            poke(p + 1, prev_fl);
            int after = p + combined;
            if (after < g_sh_heap_end) poke(after + 1, peek(after + 1) & ~2);
        }
        return oldp;
    }
    int *np = (int *)malloc(n);
    if (!np) return (void *)0;
    int *op = (int *)oldp;
    int oldn = old_bsz - 2;
    int lim = (oldn < (int)n) ? oldn : (int)n;
    int i;
    for (i = 0; i < lim; i++) np[i] = op[i];
    free(oldp);
    return (void *)np;
}

static int isspace(int c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }
static int isdigit(int c) { return c >= '0' && c <= '9'; }
static int isalpha(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static int isalnum(int c) { return isalpha(c) || isdigit(c); }
static int isxdigit(int c) { return isdigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
static int toupper(int c) { return (c >= 'a' && c <= 'z') ? (c - 32) : c; }
static int tolower(int c) { return (c >= 'A' && c <= 'Z') ? (c + 32) : c; }

typedef int FILE;
#define stdin  ((FILE *)1)
#define stdout ((FILE *)2)
#define stderr ((FILE *)3)
#define EOF    (-1)
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

static void sh_puts_con(const char *s) {
    int i = 0;
    while (s[i]) { putc(s[i]); i++; }
}

static void perror(const char *s) {
    sh_puts_con("err: ");
    if (s) sh_puts_con(s);
    putc('\n');
}

static int sh_vfmt(char *buf, int cap, const char *fmt, int *ap) {
    int pos = 0, fi = 0, ai = 0;
    while (fmt[fi] && pos < cap - 1) {
        if (fmt[fi] != '%') { buf[pos++] = fmt[fi++]; continue; }
        fi++;
        int zpad = 0, width = 0, prec = -1;
        while (fmt[fi] == '0' || fmt[fi] == '-') {
            if (fmt[fi] == '0') zpad = 1;
            fi++;
        }
        if (fmt[fi] == '*') { width = ap[ai++]; fi++; }
        else { while (fmt[fi] >= '0' && fmt[fi] <= '9') { width = width * 10 + (fmt[fi++] - '0'); } }
        if (fmt[fi] == '.') {
            fi++;
            if (fmt[fi] == '*') { prec = ap[ai++]; fi++; }
            else {
                prec = 0;
                while (fmt[fi] >= '0' && fmt[fi] <= '9') { prec = prec * 10 + (fmt[fi++] - '0'); }
            }
        }
        while (fmt[fi] == 'l' || fmt[fi] == 'z') fi++;
        char c = fmt[fi++];
        if (c == '%') { buf[pos++] = '%'; }
        else if (c == 'c') { buf[pos++] = ap[ai++]; }
        else if (c == 's') {
            const char *s = (const char *)ap[ai++];
            if (!s) s = "(null)";
            int j = 0;
            while (s[j] && (prec < 0 || j < prec) && pos < cap - 1) buf[pos++] = s[j++];
        } else if (c == 'd' || c == 'i' || c == 'u') {
            int v = ap[ai++];
            if ((c == 'd' || c == 'i') && v < 0) {
                if (pos < cap - 1) buf[pos++] = '-';
                v = -v;
            }
            char tmp[24]; int tn = 0;
            if (v == 0) tmp[tn++] = '0';
            else {
                while (v > 0 && tn < 23) { tmp[tn++] = '0' + (v % 10); v = v / 10; }
            }
            while (tn < width && tn < 23) tmp[tn++] = zpad ? '0' : ' ';
            while (tn > 0 && pos < cap - 1) buf[pos++] = tmp[--tn];
        } else if (c == 'x' || c == 'X') {
            int v = ap[ai++];
            int t1 = 1 << 16;
            int nibs = (t1 << 16) ? 16 : 8;
            char tmp[20]; int tn = 0;
            if (v == 0) tmp[tn++] = '0';
            else {
                int k;
                for (k = 0; k < nibs && v != 0; k++) {
                    int d = v & 15;
                    tmp[tn++] = (d < 10) ? ('0' + d) : ((c == 'X' ? 'A' : 'a') + d - 10);
                    v = (v >> 4) & ~(15 << (nibs * 4 - 4));
                }
            }
            while (tn < width && tn < 19) tmp[tn++] = zpad ? '0' : ' ';
            while (tn > 0 && pos < cap - 1) buf[pos++] = tmp[--tn];
        }
    }
    buf[pos] = 0;
    return pos;
}

#ifdef __MAYN_MEX2__
static size_t fwrite(const void *ptr, size_t sz, size_t cnt, FILE *f);
static void sh_fflush_all(void);
#endif

static int snprintf(char *buf, size_t n, const char *fmt, ...) {
    int *ap = (int *)&fmt + 1;
    return sh_vfmt(buf, n, fmt, ap);
}

static int fprintf(FILE *f, const char *fmt, ...) {
    char tmp[256];
    int *ap = (int *)&fmt + 1;
    int len = sh_vfmt(tmp, 256, fmt, ap);
#ifdef __MAYN_MEX2__
    if (f) fwrite(tmp, 1, len, f);
    else   sh_puts_con(tmp);
#else
    (void)f;
    sh_puts_con(tmp);
#endif
    return len;
}

static int printf(const char *fmt, ...) {
    char tmp[256];
    int *ap = (int *)&fmt + 1;
    int len = sh_vfmt(tmp, 256, fmt, ap);
#ifdef __MAYN_MEX2__
    fwrite(tmp, 1, len, stdout);
#else
    sh_puts_con(tmp);
#endif
    return len;
}

static size_t strlen(const char *s) {
    int n = 0;
    while (s[n]) n++;
    return n;
}

static int strcmp(const char *a, const char *b) {
    int i = 0;
    while (a[i] && b[i] && a[i] == b[i]) i++;
    return a[i] - b[i];
}

static int strncmp(const char *a, const char *b, size_t n) {
    int i;
    for (i = 0; i < n; i++) {
        if (a[i] != b[i] || a[i] == 0) return a[i] - b[i];
    }
    return 0;
}

static char *strcpy(char *d, const char *s) {
    int i = 0;
    while (s[i]) { d[i] = s[i]; i++; }
    d[i] = 0;
    return d;
}

static char *strncpy(char *d, const char *s, size_t n) {
    int i = 0;
    while (i < n && s[i]) { d[i] = s[i]; i++; }
    while (i < n) { d[i] = 0; i++; }
    return d;
}

static char *strdup(const char *s) {
    size_t n = strlen(s) + 1;
    char *p = (char *)malloc(n);
    if (!p) return (char *)0;
    int i;
    for (i = 0; i < n; i++) p[i] = s[i];
    return p;
}

static char *strchr(const char *s, int c) {
    int i = 0;
    while (s[i]) {
        if (s[i] == c) return (char *)(s + i);
        i++;
    }
    return (char *)0;
}

static char *strrchr(const char *s, int c) {
    char *last = (char *)0;
    int i = 0;
    while (s[i]) {
        if (s[i] == c) last = (char *)(s + i);
        i++;
    }
    return last;
}

static char *strstr(const char *hay, const char *needle) {
    int hl = strlen(hay), nl = strlen(needle), i, j;
    if (nl == 0) return (char *)hay;
    for (i = 0; i <= hl - nl; i++) {
        int ok = 1;
        for (j = 0; j < nl; j++) if (hay[i + j] != needle[j]) { ok = 0; break; }
        if (ok) return (char *)(hay + i);
    }
    return (char *)0;
}

static void *memcpy(void *dst, const void *src, size_t n) {
    char *d = (char *)dst;
    const char *s = (const char *)src;
    int i;
    for (i = 0; i < n; i++) d[i] = s[i];
    return dst;
}

static void *memset(void *dst, int v, size_t n) {
    char *d = (char *)dst;
    int i;
    for (i = 0; i < n; i++) d[i] = v;
    return dst;
}

static int64_t strtoll(const char *s, char **endp, int base) {
    int i = 0, sign = 1;
    while (isspace(s[i])) i++;
    if (s[i] == '-') { sign = -1; i++; }
    else if (s[i] == '+') i++;
    if (base == 0) {
        if (s[i] == '0' && (s[i + 1] == 'x' || s[i + 1] == 'X')) { base = 16; i += 2; }
        else base = 10;
    } else if (base == 16 && s[i] == '0' && (s[i + 1] == 'x' || s[i + 1] == 'X')) {
        i += 2;
    }
    int v = 0;
    while (s[i]) {
        int d = -1;
        char c = s[i];
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        if (d < 0 || d >= base) break;
        v = v * base + d;
        i++;
    }
    if (endp) *endp = (char *)(s + i);
    return v * sign;
}

static uint64_t strtoull(const char *s, char **endp, int base) {
    return strtoll(s, endp, base);
}

static void exit(int code) {
#ifdef __MAYN_MEX2__
    sh_fflush_all();
    sh_sys3(1, code, 0, 0);
#else
    poke(CC_IPC_BASE + 1, code);
    poke(CC_IPC_BASE, 0);
    halt();
#endif
}

#ifdef __MAYN_MEX2__
#define SHF_SLOTS 8
#define SHF_BUFSZ 512
int  g_shf_used[SHF_SLOTS];
int  g_shf_fd[SHF_SLOTS];
int  g_shf_wr[SHF_SLOTS];
int  g_shf_pos[SHF_SLOTS];
int  g_shf_len[SHF_SLOTS];
char g_shf_buf[SHF_SLOTS * SHF_BUFSZ];

static void sh_fflush_slot(int s) {
    if (s >= 0 && s < SHF_SLOTS && g_shf_used[s] && g_shf_wr[s] && g_shf_len[s] > 0) {
        sh_sys3(3, g_shf_fd[s], (int)&g_shf_buf[s * SHF_BUFSZ], g_shf_len[s]);
        g_shf_len[s] = 0;
    }
}

static void sh_fflush_all(void) {
    int s;
    for (s = 0; s < SHF_SLOTS; s++) sh_fflush_slot(s);
}

static FILE *fopen(const char *path, const char *mode) {
    int is_w = (mode && (mode[0] == 'w' || mode[0] == 'a')) ? 1 : 0;
    int flags = is_w ? ((mode[0] == 'a') ? 21 : 13) : 0;
    int fd = sh_sys3(4, (int)path, flags, 0); /* SYS_OPEN */
    if (fd < 0) return (FILE *)0;
    int s;
    for (s = 0; s < SHF_SLOTS; s++) {
        if (!g_shf_used[s]) {
            g_shf_used[s] = 1;
            g_shf_fd[s]   = fd;
            g_shf_wr[s]   = is_w;
            g_shf_pos[s]  = 0;
            g_shf_len[s]  = 0;
            return (FILE *)(100 + s);
        }
    }
    return (FILE *)(fd + 1);
}

static int fclose(FILE *f) {
    if (!f) return -1;
    int h = (int)f;
    if (h >= 100 && h < 100 + SHF_SLOTS) {
        int s = h - 100;
        sh_fflush_slot(s);
        int fd = g_shf_fd[s];
        g_shf_used[s] = 0;
        return sh_sys3(5, fd, 0, 0);
    }
    return sh_sys3(5, h - 1, 0, 0); /* SYS_CLOSE */
}

static size_t fread(void *ptr, size_t sz, size_t cnt, FILE *f) {
    if (!f || sz <= 0 || cnt <= 0) return 0;
    int total = (int)(sz * cnt);
    char *dst = (char *)ptr;
    int h = (int)f;
    if (h >= 100 && h < 100 + SHF_SLOTS) {
        int s = h - 100;
        int done = 0;
        char *b = &g_shf_buf[s * SHF_BUFSZ];
        while (done < total) {
            int avail = g_shf_len[s] - g_shf_pos[s];
            if (avail > 0) {
                int take = (total - done < avail) ? (total - done) : avail;
                int i;
                for (i = 0; i < take; i++) dst[done + i] = b[g_shf_pos[s] + i];
                g_shf_pos[s] += take;
                done += take;
            } else if (total - done >= SHF_BUFSZ) {
                int n = sh_sys3(2, g_shf_fd[s], (int)(dst + done), total - done);
                if (n <= 0) break;
                done += n;
            } else {
                int n = sh_sys3(2, g_shf_fd[s], (int)b, SHF_BUFSZ);
                if (n <= 0) break;
                g_shf_pos[s] = 0;
                g_shf_len[s] = n;
            }
        }
        return (sz == 1) ? (size_t)done : (size_t)(done / (int)sz);
    }
    int n = sh_sys3(2, h - 1, (int)ptr, total); /* SYS_READ */
    return (n > 0) ? ((sz == 1) ? (size_t)n : (size_t)(n / (int)sz)) : 0;
}

static size_t fwrite(const void *ptr, size_t sz, size_t cnt, FILE *f) {
    if (!f || sz <= 0 || cnt <= 0) return 0;
    int total = (int)(sz * cnt);
    const char *src = (const char *)ptr;
    int h = (int)f;
    if (h >= 100 && h < 100 + SHF_SLOTS) {
        int s = h - 100;
        char *b = &g_shf_buf[s * SHF_BUFSZ];
        if (total >= SHF_BUFSZ) {
            sh_fflush_slot(s);
            int n = sh_sys3(3, g_shf_fd[s], (int)src, total);
            return (n > 0) ? ((sz == 1) ? (size_t)n : (size_t)(n / (int)sz)) : 0;
        }
        int i;
        for (i = 0; i < total; i++) {
            b[g_shf_len[s]++] = src[i];
            if (g_shf_len[s] >= SHF_BUFSZ) sh_fflush_slot(s);
        }
        return cnt;
    }
    int n = sh_sys3(3, h - 1, (int)ptr, total); /* SYS_WRITE */
    return (n > 0) ? ((sz == 1) ? (size_t)n : (size_t)(n / (int)sz)) : 0;
}

static int fseek(FILE *f, int off, int whence) {
    if (!f) return -1;
    int h = (int)f;
    if (h >= 100 && h < 100 + SHF_SLOTS) {
        int s = h - 100;
        if (g_shf_wr[s]) sh_fflush_slot(s);
        else if (whence == SEEK_CUR) off -= (g_shf_len[s] - g_shf_pos[s]);
        g_shf_pos[s] = 0;
        g_shf_len[s] = 0;
        return (sh_sys3(33, g_shf_fd[s], off, whence) < 0) ? -1 : 0;
    }
    return (sh_sys3(33, h - 1, off, whence) < 0) ? -1 : 0;
}

static int ftell(FILE *f) {
    if (!f) return -1;
    int h = (int)f;
    if (h >= 100 && h < 100 + SHF_SLOTS) {
        int s = h - 100;
        int kpos = sh_sys3(33, g_shf_fd[s], 0, SEEK_CUR);
        if (kpos < 0) return -1;
        return g_shf_wr[s] ? (kpos + g_shf_len[s]) : (kpos - (g_shf_len[s] - g_shf_pos[s]));
    }
    return sh_sys3(33, h - 1, 0, SEEK_CUR);
}

static int fputc(int c, FILE *f) {
    char ch = (char)c;
    return (fwrite(&ch, 1, 1, f) == 1) ? (unsigned char)ch : EOF;
}

static int fputs(const char *s, FILE *f) {
    if (!s || !f) return -1;
    int len = 0;
    while (s[len]) len++;
    if (len == 0) return 0;
    return (fwrite(s, 1, len, f) == (size_t)len) ? 0 : -1;
}

static int fgetc(FILE *f) {
    char c;
    if (fread(&c, 1, 1, f) != 1) return EOF;
    return (unsigned char)c;
}

static char *getenv(const char *name) {
    return (char *)sh_sys3(41, (int)name, 0, 0);
}
#endif

#endif
