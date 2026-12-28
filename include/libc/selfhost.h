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
#define CC_IPC_BASE  0x108000
#define CC_SRC_BASE  0x108010
#define CC_OUT_BASE  0x130000
#else
#define CC_IPC_BASE  0x88000
#define CC_SRC_BASE  0x88010
#define CC_OUT_BASE  0x8A000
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
 *   - MAYN32: 64Kw (256 KB) in SHRAM [0xB0000..0xBFFFF] when SHRAM >= 256Kw
 *             (leaving 0x8800..0xF000 = 26.6Kw pure stack!), with automatic
 *             LRAM fallback [0x8800..0xE600] on 64Kw RTL.
 * Block header (2 words at p-2): [0]=size (words incl. header), [1]=free (1/0) */
int g_sh_heap_init;
int g_sh_heap_base;
int g_sh_heap_end;

static void sh_heap_reset(void) {
    if (!g_sh_heap_base) {
        g_sh_heap_base = CC_HEAP_BASE;
        g_sh_heap_end  = CC_HEAP_END;
    }
    int total = g_sh_heap_end - g_sh_heap_base;
    poke(g_sh_heap_base + 0, total);
    poke(g_sh_heap_base + 1, 1);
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
    asm("    #0x100011 ~> IP");
#else
    asm("    #0x80011 ~> IP");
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
    int b = sh_sys3(16, 0, 0, 0); /* SYS_BANK_ALLOC */
    int base = (b >= 0) ? sh_sys3(18, 1, b, 0) : 0; /* SYS_BANK_MAP(1, b) */
    if (base) {
        g_sh_heap_base = base;
#ifdef __MAYN64__
        g_sh_heap_end  = base + 65536;
#else
        g_sh_heap_end  = base + 16384;
#endif
    } else {
        g_sh_heap_base = CC_HEAP_BASE;
        g_sh_heap_end  = CC_HEAP_END;
    }
#else
    mux_map(0, 0x100, 0); /* Map SHRAM onto Window 0 */
    g_sh_heap_base = CC_HEAP_BASE;
    g_sh_heap_end  = CC_HEAP_END;
#ifndef __MAYN64__
    /* Enumerate System Control (Tile 0x380) on Window 2 (0x180000) for SHRAM size */
    mux_map(2, 0x380, 0);
    if (peek(0x180000) == 0x4D535953) {
        int n = peek(0x180003);
        int i;
        for (i = 0; i < n; i++) {
            int b = 0x181000 + i * 8;
            if (peek(b + 0) == 2 && peek(b + 4) >= 0x40000) {
                g_sh_heap_base = 0xB0000; /* SHRAM offset 0x30000 */
                g_sh_heap_end  = 0xC0000; /* 64Kw (256 KB) heap! */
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
    if (n <= 0) n = 1;
    int need = n + 2;
    int p = g_sh_heap_base;
    while (p < g_sh_heap_end) {
        int bsz = peek(p);
        int bfr = peek(p + 1);
        if (bsz <= 0) break;
        if (bfr && bsz >= need) {
            if (bsz >= need + 4) {
                poke(p, need);
                poke(p + 1, 0);
                poke(p + need, bsz - need);
                poke(p + need + 1, 1);
            } else {
                poke(p + 1, 0);
            }
            return (void *)(p + 2);
        }
        p += bsz;
    }
    return (void *)0;
}

static void free(void *ptr) {
    if (!ptr) return;
    int hdr = (int)ptr - 2;
    if (hdr < g_sh_heap_base || hdr >= g_sh_heap_end) return;
    poke(hdr + 1, 1);
    /* Coalesce adjacent free blocks */
    int p = g_sh_heap_base;
    while (p < g_sh_heap_end) {
        int bsz = peek(p);
        if (bsz <= 0) break;
        if (peek(p + 1)) {
            int nxt = p + bsz;
            while (nxt < g_sh_heap_end && peek(nxt) > 0 && peek(nxt + 1)) {
                bsz += peek(nxt);
                poke(p, bsz);
                nxt = p + bsz;
            }
        }
        p += bsz;
    }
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
    int *np = (int *)malloc(n);
    if (!np) return (void *)0;
    if (oldp) {
        int *op = (int *)oldp;
        int oldn = peek((int)op - 2) - 2;
        int lim = (oldn < n) ? oldn : n;
        int i;
        for (i = 0; i < lim; i++) np[i] = op[i];
        free(oldp);
    }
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
#define stderr ((FILE *)2)
#define stdout ((FILE *)1)

static void sh_puts_con(const char *s) {
    int i = 0;
    while (s[i]) { putc(s[i]); i++; }
}

static void perror(const char *s) {
    sh_puts_con("err: ");
    sh_puts_con(s);
    putc('\n');
}

static int sh_vfmt(char *buf, int cap, const char *fmt, int *ap) {
    int pos = 0, fi = 0, ai = 0;
    while (fmt[fi] && pos < cap - 1) {
        if (fmt[fi] != '%') { buf[pos++] = fmt[fi++]; continue; }
        fi++;
        while (fmt[fi] == '0' || fmt[fi] == '-' || (fmt[fi] >= '1' && fmt[fi] <= '9') || fmt[fi] == '.') fi++;
        while (fmt[fi] == 'l') fi++;
        char c = fmt[fi++];
        if (c == '%') { buf[pos++] = '%'; }
        else if (c == 'c') { buf[pos++] = ap[ai++]; }
        else if (c == 's') {
            const char *s = (const char *)ap[ai++];
            if (!s) s = "(null)";
            int j = 0;
            while (s[j] && pos < cap - 1) buf[pos++] = s[j++];
        } else if (c == 'd' || c == 'u') {
            int v = ap[ai++];
            if (c == 'd' && v < 0) { buf[pos++] = '-'; v = -v; }
            if (v == 0) { if (pos < cap - 1) buf[pos++] = '0'; }
            else {
                char tmp[24]; int tn = 0;
                while (v > 0 && tn < 23) { tmp[tn++] = '0' + (v % 10); v = v / 10; }
                while (tn > 0 && pos < cap - 1) buf[pos++] = tmp[--tn];
            }
        } else if (c == 'x' || c == 'X') {
            int v = ap[ai++];
            if (v == 0) { if (pos < cap - 1) buf[pos++] = '0'; }
            else {
                int t1 = 1 << 16;
                int nibs = (t1 << 16) ? 16 : 8;
                int started = 0, k;
                for (k = nibs - 1; k >= 0; k--) {
                    int d = (v >> (k * 4)) & 15;
                    if (d != 0 || started || k == 0) {
                        started = 1;
                        if (pos < cap - 1) buf[pos++] = (d < 10) ? ('0' + d) : ('a' + d - 10);
                    }
                }
            }
        }
    }
    buf[pos] = 0;
    return pos;
}

static int snprintf(char *buf, size_t n, const char *fmt, ...) {
    int *ap = (int *)&fmt + 1;
    return sh_vfmt(buf, n, fmt, ap);
}

static int fprintf(FILE *f, const char *fmt, ...) {
    (void)f;
    char tmp[128];
    int *ap = (int *)&fmt + 1;
    int len = sh_vfmt(tmp, 128, fmt, ap);
    sh_puts_con(tmp);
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
    asm("    PUSH 0"); asm("    PUSH 0"); asm("    PUSH #FP+2"); asm("    PUSH 1");
    asm("    _sh_ex_ret ~> RP");
#ifdef __MAYN64__
    asm("    #0x100011 ~> IP");
#else
    asm("    #0x80011 ~> IP");
#endif
    asm("_sh_ex_ret:");
#else
    poke(CC_IPC_BASE + 1, code);
    poke(CC_IPC_BASE, 0);
    halt();
#endif
}

#ifdef __MAYN_MEX2__
typedef int FILE;
#define EOF (-1)

static FILE *fopen(const char *path, const char *mode) {
    int flags = (mode && (mode[0] == 'w' || mode[0] == 'a')) ? 13 : 0;
    int fd = sh_sys3(4, (int)path, flags, 0); /* SYS_OPEN */
    if (fd < 0) return (FILE *)0;
    return (FILE *)(fd + 1);
}

static int fclose(FILE *f) {
    if (!f) return -1;
    return sh_sys3(5, (int)f - 1, 0, 0); /* SYS_CLOSE */
}

static size_t fread(void *ptr, size_t sz, size_t cnt, FILE *f) {
    if (!f || sz <= 0 || cnt <= 0) return 0;
    int n = sh_sys3(2, (int)f - 1, (int)ptr, (int)(sz * cnt)); /* SYS_READ */
    return (n > 0) ? (size_t)(n / sz) : 0;
}

static size_t fwrite(const void *ptr, size_t sz, size_t cnt, FILE *f) {
    if (!f || sz <= 0 || cnt <= 0) return 0;
    int n = sh_sys3(3, (int)f - 1, (int)ptr, (int)(sz * cnt)); /* SYS_WRITE */
    return (n > 0) ? (size_t)(n / sz) : 0;
}

static int fgetc(FILE *f) {
    char c;
    if (fread(&c, 1, 1, f) != 1) return EOF;
    return (unsigned char)c;
}
#endif

#endif
