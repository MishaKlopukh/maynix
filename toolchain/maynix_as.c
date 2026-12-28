#ifndef __MAYN__
#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#else
#define CC_HEAP_BASE 0x5200
#include "../include/libc/selfhost.h"
#ifndef __MAYN_MEX2__
#define MAYN_SHRAM_DAEMON 1
#endif
#endif

/* -------------------------------------------------------------------------- */
/* Endianness & Globals                                                       */
/* -------------------------------------------------------------------------- */

#ifdef __MAYN32__
static int g_bits = 32;
#else
static int g_bits = 64;
#endif
static int g_opt  = 0;
static int g_verb = 0;
static int g_obj_mode = 0;
#ifdef __MAYN_MEX2__
static int g_wide_relocs = 1;
#else
static int g_wide_relocs = 0;
#endif
static int64_t g_strip_org = 0;

#ifndef __MAYN__
static inline uint32_t bswap32_be(uint32_t v) {
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    return v;
#else
    return __builtin_bswap32(v);
#endif
}

static inline uint64_t bswap64_be(uint64_t v) {
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    return v;
#else
    return __builtin_bswap64(v);
#endif
}
#endif

static char *xstrdup(const char *s) {
    size_t n = strlen(s) + 1;
    char *p = malloc(n);
    if (!p) { perror("malloc"); exit(1); }
    memcpy(p, s, n);
    return p;
}

static char *xstrndup(const char *s, size_t n) {
    char *p = malloc(n + 1);
    if (!p) { perror("malloc"); exit(1); }
    memcpy(p, s, n);
    p[n] = '\0';
    return p;
}

static int fits_signed(int64_t v, int bits) {
    if (bits >= 64) return 1;
    int64_t min = -(int64_t)(1ULL << (bits - 1));
    int64_t max = (int64_t)((1ULL << (bits - 1)) - 1);
    return v >= min && v <= max;
}

static int fits_unsigned(int64_t v, int bits) {
    uint64_t hi = (1ULL << bits) - 1;
    return v >= 0 && (uint64_t)v <= hi;
}

static void fail_at(const char *file, int line, const char *msg) {
    fprintf(stderr, "mayn_as: %s:%d: %s\n", file ? file : "<input>", line, msg);
    exit(1);
}

static void fail_msg(const char *file, int line, const char *msg, const char *detail) {
    fprintf(stderr, "mayn_as: %s:%d: %s: %s\n", file ? file : "<input>", line, msg, detail);
    exit(1);
}

/* -------------------------------------------------------------------------- */
/* String / Path Helpers                                                      */
/* -------------------------------------------------------------------------- */

static const char *skip_ws(const char *s) {
    while (*s == ' ' || *s == '\t' || *s == '\r') s++;
    return s;
}

static void rtrim(char *s) {
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r' || s[n - 1] == '\n')) {
        s[--n] = '\0';
    }
}

static void strip_comment(char *s) {
    int in_str = 0;
    for (int i = 0; s[i]; i++) {
        if (s[i] == '"' && (i == 0 || s[i - 1] != '\\')) {
            in_str = !in_str;
        } else if (!in_str && s[i] == '/' && s[i + 1] == '/') {
            s[i] = '\0';
            break;
        }
    }
}

static int ieq_prefix(const char *s, const char *kw) {
    size_t n = strlen(kw);
    for (size_t i = 0; i < n; i++) {
        if (tolower((unsigned char)s[i]) != tolower((unsigned char)kw[i])) return 0;
    }
    return s[n] == '\0' || isspace((unsigned char)s[n]) || s[n] == ',' || s[n] == ';';
}

#ifdef __MAYN__
static void soc_add(char *buf, int *pos, const char *line) {
    int i = 0;
    while (line[i]) { buf[*pos] = line[i]; (*pos)++; i++; }
    buf[*pos] = '\n'; (*pos)++;
}

static char *build_builtin_soc_masm(void) {
    char *b = (char *)malloc(2048);
    int p = 0;
    soc_add(b, &p, ".const MUX_IDX 0x0008");
    soc_add(b, &p, ".const MUX_TILE 0x0009");
    soc_add(b, &p, ".const MUX_OFFSET 0x000A");
    soc_add(b, &p, ".const MUX_CTRL 0x000B");
    soc_add(b, &p, ".const PORTAL_IDX 0x000E");
    soc_add(b, &p, ".const PORTAL_CFG 0x000F");
    soc_add(b, &p, ".const ALU_A 0x0010");
    soc_add(b, &p, ".const ALU_B 0x0011");
    soc_add(b, &p, ".const ALU_ADD 0x0014");
    soc_add(b, &p, ".const ALU_SUB 0x0015");
    soc_add(b, &p, ".const ALU_MUL 0x0016");
    soc_add(b, &p, ".const ALU_AND 0x0017");
    soc_add(b, &p, ".const ALU_OR 0x0018");
    soc_add(b, &p, ".const ALU_XOR 0x0019");
    soc_add(b, &p, ".const ALU_SHL 0x001A");
    soc_add(b, &p, ".const ALU_SHR 0x001B");
    soc_add(b, &p, ".const ALU_ASR 0x001C");
    soc_add(b, &p, ".const ALU_EQ 0x001D");
    soc_add(b, &p, ".const ALU_LT 0x001E");
    soc_add(b, &p, ".const ALU_LTU 0x001F");
    soc_add(b, &p, ".const TIMER_CYCLES 0x0020");
    soc_add(b, &p, ".const UART_TX 0x0030");
    soc_add(b, &p, ".const UART_RX 0x0031");
    soc_add(b, &p, ".const UART_STATUS 0x0032");
    soc_add(b, &p, ".macro HALT");
    soc_add(b, &p, "    0 ~> IP");
    soc_add(b, &p, ".endm");
    soc_add(b, &p, ".macro CALL target");
    soc_add(b, &p, "    target ~> IP");
    soc_add(b, &p, ".endm");
    soc_add(b, &p, ".macro RET");
    soc_add(b, &p, "    #RP ~> IP");
    soc_add(b, &p, ".endm");
    soc_add(b, &p, ".macro JMP target");
    soc_add(b, &p, "    target ~> IP");
    soc_add(b, &p, ".endm");
    soc_add(b, &p, ".macro JMP_IF cond, target");
    soc_add(b, &p, "    cond ~> RC");
    soc_add(b, &p, "    target ~> RA");
    soc_add(b, &p, "    .done_\\@ ~> RB");
    soc_add(b, &p, "    #SW ~> IP");
    soc_add(b, &p, ".done_\\@:");
    soc_add(b, &p, ".endm");
    soc_add(b, &p, ".macro PUSH src");
    soc_add(b, &p, "    SP-1 ~> SP");
    soc_add(b, &p, "    src ~> SP+0");
    soc_add(b, &p, ".endm");
    soc_add(b, &p, ".macro POP dst");
    soc_add(b, &p, "    #SP+0 ~> dst");
    soc_add(b, &p, "    SP+1 ~> SP");
    soc_add(b, &p, ".endm");
    soc_add(b, &p, ".macro ALU_OP op, a, b, dst");
    soc_add(b, &p, "    a ~> ALU_A");
    soc_add(b, &p, "    b ~> ALU_B");
    soc_add(b, &p, "    #op ~> dst");
    soc_add(b, &p, ".endm");
    soc_add(b, &p, ".macro ADD a, b, dst");
    soc_add(b, &p, "    ALU_OP ALU_ADD, a, b, dst");
    soc_add(b, &p, ".endm");
    soc_add(b, &p, ".macro SUB a, b, dst");
    soc_add(b, &p, "    ALU_OP ALU_SUB, a, b, dst");
    soc_add(b, &p, ".endm");
    soc_add(b, &p, ".macro MUL a, b, dst");
    soc_add(b, &p, "    ALU_OP ALU_MUL, a, b, dst");
    soc_add(b, &p, ".endm");
    soc_add(b, &p, ".macro AND a, b, dst");
    soc_add(b, &p, "    ALU_OP ALU_AND, a, b, dst");
    soc_add(b, &p, ".endm");
    soc_add(b, &p, ".macro OR a, b, dst");
    soc_add(b, &p, "    ALU_OP ALU_OR, a, b, dst");
    soc_add(b, &p, ".endm");
    soc_add(b, &p, ".macro XOR a, b, dst");
    soc_add(b, &p, "    ALU_OP ALU_XOR, a, b, dst");
    soc_add(b, &p, ".endm");
    soc_add(b, &p, ".macro LT a, b, dst");
    soc_add(b, &p, "    ALU_OP ALU_LT, a, b, dst");
    soc_add(b, &p, ".endm");
    b[p] = 0;
    return b;
}
#endif

static char *read_file_all(const char *path) {
#ifdef MAYN_SHRAM_DAEMON
    if (path && strstr(path, "soc.masm")) return build_builtin_soc_masm();
    int len = peek(CC_IPC_BASE + 3);
    char *buf = (char *)malloc(len + 2);
    int i;
    for (i = 0; i < len; i++) buf[i] = peek(CC_SRC_BASE + i);
    buf[len] = 0;
    return buf;
#else
    FILE *f = fopen(path, "rb");
#ifdef __MAYN_MEX2__
    if (!f && path && strstr(path, "soc.masm")) {
        f = fopen("/include/maynix/soc.masm", "rb");
        if (!f) return build_builtin_soc_masm();
    }
#endif
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = malloc((size_t)sz + 1);
    if (!buf) { perror("malloc"); fclose(f); exit(1); }
    if (sz > 0 && fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
        perror("fread");
        free(buf);
        fclose(f);
        exit(1);
    }
    buf[sz] = '\0';
    fclose(f);
    return buf;
#endif
}

static char *join_dir(const char *base_file, const char *inc_path) {
    if (inc_path[0] == '/') return xstrdup(inc_path);
    const char *slash = strrchr(base_file, '/');
    if (!slash) return xstrdup(inc_path);
    size_t dlen = (size_t)(slash - base_file) + 1;
    size_t ilen = strlen(inc_path);
    char *out = malloc(dlen + ilen + 1);
    if (!out) { perror("malloc"); exit(1); }
    memcpy(out, base_file, dlen);
    memcpy(out + dlen, inc_path, ilen + 1);
    return out;
}

/* -------------------------------------------------------------------------- */
/* Symbol Table (Labels & Constants)                                          */
/* -------------------------------------------------------------------------- */

typedef struct {
    char   *name;
    int64_t val;
    int     is_label;
    int     defined;
    int     is_local;
    int     next_hash;
} Symbol;

#define SYM_HASH_BUCKETS 1024
static Symbol *g_syms = NULL;
static size_t  g_sym_count = 0, g_sym_cap = 0;
static int     g_sym_buckets[SYM_HASH_BUCKETS];
static int     g_sym_hash_init = 0;

static void sym_hash_reset(void) {
    for (int i = 0; i < SYM_HASH_BUCKETS; i++) g_sym_buckets[i] = -1;
    g_sym_hash_init = 1;
}

static int sym_hash_str(const char *s) {
    int h = 5381;
    for (int i = 0; s[i]; i++) h = ((h << 5) + h) ^ (unsigned char)s[i];
    return h & (SYM_HASH_BUCKETS - 1);
}

static Symbol *sym_find(const char *name) {
    if (!g_sym_hash_init) sym_hash_reset();
    int b = sym_hash_str(name);
    for (int idx = g_sym_buckets[b]; idx >= 0; idx = g_syms[idx].next_hash) {
        if (strcmp(g_syms[idx].name, name) == 0) return &g_syms[idx];
    }
    return NULL;
}

static void sym_set(const char *name, int64_t val, int is_label, const char *file, int line) {
    Symbol *s = sym_find(name);
    if (s) {
        if (is_label && s->defined && !s->is_label) {
            fail_msg(file, line, "label conflicts with constant", name);
        }
        s->val = val;
        s->is_label = is_label;
        s->defined = 1;
        return;
    }
    if (g_sym_count == g_sym_cap) {
        g_sym_cap = g_sym_cap ? g_sym_cap * 2 : 64;
        g_syms = realloc(g_syms, g_sym_cap * sizeof(Symbol));
        if (!g_syms) { perror("symbols realloc"); exit(1); }
    }
    int b = sym_hash_str(name);
    int idx = (int)g_sym_count;
    g_syms[idx].name = xstrdup(name);
    g_syms[idx].val = val;
    g_syms[idx].is_label = is_label;
    g_syms[idx].defined = 1;
    g_syms[idx].is_local = 0;
    g_syms[idx].next_hash = g_sym_buckets[b];
    g_sym_buckets[b] = idx;
    g_sym_count++;
}

static void sym_mark_local(const char *name) {
    Symbol *s = sym_find(name);
    if (s) { s->is_local = 1; return; }
    if (g_sym_count == g_sym_cap) {
        g_sym_cap = g_sym_cap ? g_sym_cap * 2 : 64;
        g_syms = realloc(g_syms, g_sym_cap * sizeof(Symbol));
        if (!g_syms) { perror("symbols realloc"); exit(1); }
    }
    int b = sym_hash_str(name);
    int idx = (int)g_sym_count;
    g_syms[idx].name = xstrdup(name);
    g_syms[idx].val = 0;
    g_syms[idx].is_label = 1;
    g_syms[idx].defined = 0;
    g_syms[idx].is_local = 1;
    g_syms[idx].next_hash = g_sym_buckets[b];
    g_sym_buckets[b] = idx;
    g_sym_count++;
}

static char g_scope[256] = "";

static char *resolve_label_name(const char *name) {
    if (name[0] == '.' && g_scope[0] != '\0') {
        size_t n = strlen(g_scope) + strlen(name) + 1;
        char *full = malloc(n);
        if (!full) { perror("malloc"); exit(1); }
        snprintf(full, n, "%s%s", g_scope, name);
        return full;
    }
    return xstrdup(name);
}

/* -------------------------------------------------------------------------- */
/* Macro Table                                                                */
/* -------------------------------------------------------------------------- */

typedef struct {
    char  *name;
    char **params;
    size_t param_count;
    char **lines;
    size_t line_count;
    size_t line_cap;
} Macro;

static Macro *g_macros = NULL;
static size_t g_macro_count = 0, g_macro_cap = 0;
static int    g_macro_uid = 0;

static Macro *macro_find(const char *name) {
    for (size_t i = 0; i < g_macro_count; i++) {
        if (strcmp(g_macros[i].name, name) == 0) return &g_macros[i];
    }
    return NULL;
}

static Macro *macro_create(const char *name) {
    if (g_macro_count == g_macro_cap) {
        g_macro_cap = g_macro_cap ? g_macro_cap * 2 : 32;
        g_macros = realloc(g_macros, g_macro_cap * sizeof(Macro));
        if (!g_macros) { perror("realloc"); exit(1); }
    }
    Macro *m = &g_macros[g_macro_count++];
    memset(m, 0, sizeof(*m));
    m->name = xstrdup(name);
    return m;
}

static void macro_add_line(Macro *m, const char *line) {
    if (m->line_count == m->line_cap) {
        m->line_cap = m->line_cap ? m->line_cap * 2 : 8;
        m->lines = realloc(m->lines, m->line_cap * sizeof(char *));
        if (!m->lines) { perror("realloc"); exit(1); }
    }
    m->lines[m->line_count++] = xstrdup(line);
}

static int is_ident_char(char c) {
    return isalnum((unsigned char)c) || c == '_' || c == '.';
}

static char *expand_macro_line(const char *tmpl, Macro *m, char **args, size_t arg_count, int uid) {
    size_t cap = strlen(tmpl) * 2 + 64;
    size_t len = 0;
    char *out = malloc(cap);
    if (!out) { perror("malloc"); exit(1); }

    const char *p = tmpl;
    while (*p) {
        /* Unique invocation id: \@ */
        if (p[0] == '\\' && p[1] == '@') {
            char tmp[32];
            int n = snprintf(tmp, sizeof(tmp), "%d", uid);
            while (len + (size_t)n + 1 >= cap) { cap *= 2; out = realloc(out, cap); }
            memcpy(out + len, tmp, (size_t)n);
            len += (size_t)n;
            p += 2;
            continue;
        }
        /* Identifier: check macro parameter substitution */
        if (isalpha((unsigned char)*p) || *p == '_' || *p == '.') {
            const char *start = p;
            while (is_ident_char(*p)) p++;
            size_t tok_len = (size_t)(p - start);
            const char *rep = start;
            size_t rep_len = tok_len;
            for (size_t i = 0; i < m->param_count && i < arg_count; i++) {
                if (strlen(m->params[i]) == tok_len && strncmp(m->params[i], start, tok_len) == 0) {
                    rep = args[i];
                    rep_len = strlen(rep);
                    break;
                }
            }
            while (len + rep_len + 1 >= cap) { cap *= 2; out = realloc(out, cap); }
            memcpy(out + len, rep, rep_len);
            len += rep_len;
            continue;
        }
        if (len + 2 >= cap) { cap *= 2; out = realloc(out, cap); }
        out[len++] = *p++;
    }
    out[len] = '\0';
    return out;
}

/* -------------------------------------------------------------------------- */
/* Expression Parser                                                          */
/* -------------------------------------------------------------------------- */

typedef struct {
    const char *p;
    const char *file;
    int         line;
    int64_t     cur_addr;
    const char *scope;
    int         allow_undef;
    int         had_undef;
    int         has_reloc;
    char        reloc_sym[64];
} ExprCtx;

static int64_t parse_expr_or(ExprCtx *ec);

static int64_t parse_expr_primary(ExprCtx *ec) {
    ec->p = skip_ws(ec->p);
    if (*ec->p == '(') {
        ec->p++;
        int64_t v = parse_expr_or(ec);
        ec->p = skip_ws(ec->p);
        if (*ec->p != ')') fail_at(ec->file, ec->line, "expected ')'");
        ec->p++;
        return v;
    }
    if (*ec->p == '-') {
        ec->p++;
        return -parse_expr_primary(ec);
    }
    if (*ec->p == '+') {
        ec->p++;
        return parse_expr_primary(ec);
    }
    if (*ec->p == '~') {
        ec->p++;
        return ~parse_expr_primary(ec);
    }
    if (*ec->p == '$') {
        ec->p++;
        return ec->cur_addr;
    }
    /* Character literal 'a' */
    if (*ec->p == '\'') {
        ec->p++;
        int64_t v = 0;
        if (*ec->p == '\\') {
            ec->p++;
            switch (*ec->p++) {
                case 'n': v = '\n'; break;
                case 'r': v = '\r'; break;
                case 't': v = '\t'; break;
                case '0': v = '\0'; break;
                case '\\': v = '\\'; break;
                case '\'': v = '\''; break;
                default: fail_at(ec->file, ec->line, "unknown escape in char literal");
            }
        } else {
            v = (unsigned char)*ec->p++;
        }
        if (*ec->p != '\'') fail_at(ec->file, ec->line, "expected closing quote");
        ec->p++;
        return v;
    }
    /* Hex: 0x... */
    if (ec->p[0] == '0' && (ec->p[1] == 'x' || ec->p[1] == 'X')) {
        ec->p += 2;
        if (!isxdigit((unsigned char)*ec->p)) fail_at(ec->file, ec->line, "expected hex digits");
        uint64_t v = 0;
        while (isxdigit((unsigned char)*ec->p)) {
            char c = *ec->p++;
            uint64_t d = (c >= '0' && c <= '9') ? (uint64_t)(c - '0')
                       : (c >= 'a' && c <= 'f') ? (uint64_t)(c - 'a' + 10)
                                                : (uint64_t)(c - 'A' + 10);
            v = (v << 4) | d;
        }
        return (int64_t)v;
    }
    /* Binary: b'0101 */
    if ((ec->p[0] == 'b' || ec->p[0] == 'B') && ec->p[1] == '\'') {
        ec->p += 2;
        if (*ec->p != '0' && *ec->p != '1') fail_at(ec->file, ec->line, "expected binary digits");
        uint64_t v = 0;
        while (*ec->p == '0' || *ec->p == '1') {
            v = (v << 1) | (uint64_t)(*ec->p++ - '0');
        }
        return (int64_t)v;
    }
    /* Decimal */
    if (isdigit((unsigned char)*ec->p)) {
        uint64_t v = 0;
        while (isdigit((unsigned char)*ec->p)) {
            v = v * 10 + (uint64_t)(*ec->p++ - '0');
        }
        return (int64_t)v;
    }
    /* Register names evaluate to their numeric address 0..7 in expressions */
    if (isalpha((unsigned char)ec->p[0]) && isalpha((unsigned char)ec->p[1]) && !is_ident_char(ec->p[2])) {
        char a = (char)toupper((unsigned char)ec->p[0]);
        char b = (char)toupper((unsigned char)ec->p[1]);
        int reg = -1;
        if (a == 'I' && b == 'P') reg = 0;
        else if (a == 'R' && b == 'P') reg = 1;
        else if (a == 'S' && b == 'P') reg = 2;
        else if (a == 'F' && b == 'P') reg = 3;
        else if (a == 'R' && b == 'A') reg = 4;
        else if (a == 'R' && b == 'B') reg = 5;
        else if (a == 'R' && b == 'C') reg = 6;
        else if (a == 'S' && b == 'W') reg = 7;
        if (reg >= 0) {
            ec->p += 2;
            return reg;
        }
    }
    /* Identifier (label or constant) */
    if (isalpha((unsigned char)*ec->p) || *ec->p == '_' || *ec->p == '.') {
        const char *start = ec->p;
        while (is_ident_char(*ec->p)) ec->p++;
        char *raw = xstrndup(start, (size_t)(ec->p - start));
        char *full = NULL;
        if (raw[0] == '.' && ec->scope && ec->scope[0] != '\0') {
            size_t n = strlen(ec->scope) + strlen(raw) + 1;
            full = malloc(n);
            snprintf(full, n, "%s%s", ec->scope, raw);
        } else {
            full = xstrdup(raw);
        }
        Symbol *s = sym_find(full);
        if (!s && full != raw) s = sym_find(raw);
        if (!s || !s->defined) {
            if (ec->allow_undef) {
                ec->had_undef = 1;
                if (g_obj_mode) {
                    ec->has_reloc = 1;
                    snprintf(ec->reloc_sym, sizeof(ec->reloc_sym), "%s", full);
                }
                free(raw);
                free(full);
                return 0;
            }
            fail_msg(ec->file, ec->line, "undefined symbol", full);
        }
        if (g_obj_mode && s->is_label) {
            ec->has_reloc = 1;
            snprintf(ec->reloc_sym, sizeof(ec->reloc_sym), ".text");
        }
        int64_t val = s->val;
        free(raw);
        free(full);
        return val;
    }

    fail_at(ec->file, ec->line, "unexpected token in expression");
    return 0;
}

static int64_t parse_expr_mul(ExprCtx *ec) {
    int64_t v = parse_expr_primary(ec);
    for (;;) {
        ec->p = skip_ws(ec->p);
        if (*ec->p == '*') { ec->p++; v *= parse_expr_primary(ec); }
        else if (*ec->p == '/') {
            ec->p++;
            int64_t r = parse_expr_primary(ec);
            if (r == 0) { if (ec->allow_undef) return 0; fail_at(ec->file, ec->line, "division by zero"); }
            v /= r;
        } else if (*ec->p == '%') {
            ec->p++;
            int64_t r = parse_expr_primary(ec);
            if (r == 0) { if (ec->allow_undef) return 0; fail_at(ec->file, ec->line, "modulo by zero"); }
            v %= r;
        } else break;
    }
    return v;
}

static int64_t parse_expr_add(ExprCtx *ec) {
    int64_t v = parse_expr_mul(ec);
    for (;;) {
        ec->p = skip_ws(ec->p);
        if (*ec->p == '+' && ec->p[1] != '>') { ec->p++; v += parse_expr_mul(ec); }
        else if (*ec->p == '-' && ec->p[1] != '>') { ec->p++; v -= parse_expr_mul(ec); }
        else break;
    }
    return v;
}

static int64_t parse_expr_shift(ExprCtx *ec) {
    int64_t v = parse_expr_add(ec);
    for (;;) {
        ec->p = skip_ws(ec->p);
        if (ec->p[0] == '<' && ec->p[1] == '<') { ec->p += 2; v = (int64_t)((uint64_t)v << (parse_expr_add(ec) & 63)); }
        else if (ec->p[0] == '>' && ec->p[1] == '>') { ec->p += 2; v = (int64_t)((uint64_t)v >> (parse_expr_add(ec) & 63)); }
        else break;
    }
    return v;
}

static int64_t parse_expr_and(ExprCtx *ec) {
    int64_t v = parse_expr_shift(ec);
    for (;;) {
        ec->p = skip_ws(ec->p);
        if (*ec->p == '&') { ec->p++; v &= parse_expr_shift(ec); }
        else break;
    }
    return v;
}

static int64_t parse_expr_xor(ExprCtx *ec) {
    int64_t v = parse_expr_and(ec);
    for (;;) {
        ec->p = skip_ws(ec->p);
        if (*ec->p == '^') { ec->p++; v ^= parse_expr_and(ec); }
        else break;
    }
    return v;
}

static int64_t parse_expr_or(ExprCtx *ec) {
    int64_t v = parse_expr_xor(ec);
    for (;;) {
        ec->p = skip_ws(ec->p);
        if (*ec->p == '|') { ec->p++; v |= parse_expr_xor(ec); }
        else break;
    }
    return v;
}

static int64_t eval_expr_reloc(const char *s, const char *file, int line, int64_t cur_addr,
                               const char *scope, int allow_undef, int *had_undef,
                               int *has_reloc, char *reloc_sym) {
    ExprCtx ec;
    ec.p = s; ec.file = file; ec.line = line; ec.cur_addr = cur_addr;
    ec.scope = scope; ec.allow_undef = allow_undef; ec.had_undef = 0;
    ec.has_reloc = 0; ec.reloc_sym[0] = '\0';
    int64_t v = parse_expr_or(&ec);
    ec.p = skip_ws(ec.p);
    if (*ec.p != '\0') {
        fail_msg(file, line, "trailing characters in expression", ec.p);
    }
    if (had_undef) *had_undef = ec.had_undef;
    if (has_reloc) *has_reloc = ec.has_reloc;
    if (reloc_sym) strcpy(reloc_sym, ec.reloc_sym);
    return v;
}

static int64_t eval_expr(const char *s, const char *file, int line, int64_t cur_addr,
                         const char *scope, int allow_undef, int *had_undef) {
    return eval_expr_reloc(s, file, line, cur_addr, scope, allow_undef, had_undef, NULL, NULL);
}

/* -------------------------------------------------------------------------- */
/* Intermediate Representation (IR)                                           */
/* -------------------------------------------------------------------------- */

typedef enum {
    IR_ORG,
    IR_LABEL,
    IR_WORD,
    IR_SPACE,
    IR_INSTR
} ir_kind_t;

typedef struct {
    ir_kind_t kind;
    char     *file;
    int       line;
    char     *scope;
    int64_t   addr;       /* assigned during relaxation */
    int       dead;       /* 1 if eliminated by optimizer */
    /* For IR_LABEL */
    char     *label;
    int       next_lbl_hash;
    /* For IR_WORD, IR_ORG, IR_SPACE */
    char     *expr;
    int64_t   val;
    /* For IR_INSTR */
    uint8_t   lit;
    uint8_t   drs;
    uint8_t   srs;
    int       auto_size;  /* 1 for ~> / <~ */
    int       swi;        /* 1 = 1-word, 0 = 2-word */
    int       ip_rel_opt; /* 1 if shortened to IP+delta */
    char     *dst_expr;
    char     *src_expr;
    int64_t   dst_val;
    int64_t   src_val;
} IRItem;

static IRItem *g_ir = NULL;
static size_t  g_ir_count = 0, g_ir_cap = 0;

static char *g_ir_last_file;
static char *g_ir_last_scope;

static IRItem *ir_push(ir_kind_t kind, const char *file, int line) {
    if (g_ir_count == g_ir_cap) {
        g_ir_cap = g_ir_cap ? g_ir_cap * 2 : 256;
        g_ir = realloc(g_ir, g_ir_cap * sizeof(IRItem));
        if (!g_ir) { perror("IR realloc"); exit(1); }
    }
    IRItem *it = &g_ir[g_ir_count++];
    memset(it, 0, sizeof(*it));
    it->kind = kind;
    if (!g_ir_last_file || strcmp(g_ir_last_file, file) != 0)
        g_ir_last_file = xstrdup(file);
    if (!g_ir_last_scope || strcmp(g_ir_last_scope, g_scope) != 0)
        g_ir_last_scope = xstrdup(g_scope);
    it->file = g_ir_last_file;
    it->line = line;
    it->scope = g_ir_last_scope;
    return it;
}

static int parse_reg_prefix(const char *s, int *reg_out, const char **after) {
    s = skip_ws(s);
    if (!isalpha((unsigned char)s[0]) || !isalpha((unsigned char)s[1])) return 0;
    if (is_ident_char(s[2])) return 0;
    char a = (char)toupper((unsigned char)s[0]);
    char b = (char)toupper((unsigned char)s[1]);
    int reg = -1;
    if (a == 'I' && b == 'P') reg = 0;
    else if (a == 'R' && b == 'P') reg = 1;
    else if (a == 'S' && b == 'P') reg = 2;
    else if (a == 'F' && b == 'P') reg = 3;
    else if (a == 'R' && b == 'A') reg = 4;
    else if (a == 'R' && b == 'B') reg = 5;
    else if (a == 'R' && b == 'C') reg = 6;
    else if (a == 'S' && b == 'W') reg = 7;
    if (reg < 0) return 0;
    *reg_out = reg;
    *after = s + 2;
    return 1;
}

static void parse_operand_str(const char *raw, const char *file, int line, uint8_t *rel_out, char **expr_out) {
    const char *s = skip_ws(raw);
    int reg = -1;
    const char *after = NULL;
    if (parse_reg_prefix(s, &reg, &after)) {
        const char *t = skip_ws(after);
        if (*t == '\0') {
            *rel_out = 0;
            char buf[8];
            snprintf(buf, sizeof(buf), "%d", reg);
            *expr_out = xstrdup(buf);
            return;
        }
        if (*t == '+' || *t == '-') {
            if (reg == 7) fail_at(file, line, "invalid selector: SW cannot be used as base register");
            *rel_out = (uint8_t)((~reg) & 7);
            if (*t == '+') {
                *expr_out = xstrdup(skip_ws(t + 1));
            } else {
                size_t n = strlen(t + 1) + 5;
                char *buf = malloc(n);
                snprintf(buf, n, "-(%s)", skip_ws(t + 1));
                *expr_out = buf;
            }
            return;
        }
    }
    *rel_out = 0;
    *expr_out = xstrdup(s);
}

/* -------------------------------------------------------------------------- */
/* Preprocessing & Statement Parsing                                          */
/* -------------------------------------------------------------------------- */

static int find_arrow(const char *s, int *out_dir, int *out_swi, int *out_auto) {
    /* dir: 1 = forward (-> => ~>), -1 = backward (<- <= <~) */
    int paren = 0;
    for (int i = 0; s[i] && s[i + 1]; i++) {
        if (s[i] == '(') paren++;
        else if (s[i] == ')') paren--;
        if (paren != 0) continue;
        if (s[i] == '-' && s[i + 1] == '>') { *out_dir = 1; *out_swi = 1; *out_auto = 0; return i; }
        if (s[i] == '=' && s[i + 1] == '>') { *out_dir = 1; *out_swi = 0; *out_auto = 0; return i; }
        if (s[i] == '~' && s[i + 1] == '>') { *out_dir = 1; *out_swi = 1; *out_auto = 1; return i; }
        if (s[i] == '<' && s[i + 1] == '-') { *out_dir = -1; *out_swi = 1; *out_auto = 0; return i; }
        if (s[i] == '<' && s[i + 1] == '=') { *out_dir = -1; *out_swi = 0; *out_auto = 0; return i; }
        if (s[i] == '<' && s[i + 1] == '~') { *out_dir = -1; *out_swi = 1; *out_auto = 1; return i; }
    }
    return -1;
}

static void process_source(char *src, const char *file, int base_line, int depth);

static void process_statement(char *stmt, const char *file, int line, int depth) {
    char *s = (char *)skip_ws(stmt);
    rtrim(s);
    if (*s == '\0') return;

    /* Label definition: name: [rest] */
    if (isalpha((unsigned char)*s) || *s == '_' || *s == '.') {
        char *p = s;
        while (is_ident_char(*p)) p++;
        if (*p == ':') {
            char *raw = xstrndup(s, (size_t)(p - s));
            if (raw[0] != '.') {
                strncpy(g_scope, raw, sizeof(g_scope) - 1);
                g_scope[sizeof(g_scope) - 1] = '\0';
            }
            char *full = resolve_label_name(raw);
            IRItem *it = ir_push(IR_LABEL, file, line);
            it->label = full;
            free(raw);
            s = (char *)skip_ws(p + 1);
            if (*s == '\0') return;
        }
    }

    /* Directives */
    if (*s == '.') {
        if (ieq_prefix(s, ".local")) {
            char *p = (char *)skip_ws(s + 6);
            char *ns = p;
            while (is_ident_char(*p)) p++;
            if (p > ns) {
                char *name = xstrndup(ns, (size_t)(p - ns));
                sym_mark_local(name);
                free(name);
            }
            return;
        }
        if (ieq_prefix(s, ".global") || ieq_prefix(s, ".extern")) {
            return; /* accepted cleanly; globals are auto-exported and externs auto-relocated */
        }
        if (ieq_prefix(s, ".org")) {
            IRItem *it = ir_push(IR_ORG, file, line);
            it->expr = xstrdup(skip_ws(s + 4));
            return;
        }
        if (ieq_prefix(s, ".space")) {
            IRItem *it = ir_push(IR_SPACE, file, line);
            it->expr = xstrdup(skip_ws(s + 6));
            return;
        }
        if (ieq_prefix(s, ".const") || ieq_prefix(s, ".equ")) {
            char *p = (char *)skip_ws(s + (ieq_prefix(s, ".const") ? 6 : 4));
            char *ns = p;
            while (is_ident_char(*p)) p++;
            if (p == ns) fail_at(file, line, "expected constant name");
            char *name = xstrndup(ns, (size_t)(p - ns));
            char *expr = (char *)skip_ws(p);
            if (*expr == '=') expr = (char *)skip_ws(expr + 1);
            int64_t val = eval_expr(expr, file, line, 0, g_scope, 0, NULL);
            sym_set(name, val, 0, file, line);
            free(name);
            return;
        }
        if (ieq_prefix(s, ".word") || ieq_prefix(s, ".data")) {
            char *p = (char *)skip_ws(s + 5);
            while (*p) {
                char *start = p;
                int paren = 0;
                while (*p && (*p != ',' || paren != 0)) {
                    if (*p == '(') paren++;
                    else if (*p == ')') paren--;
                    p++;
                }
                char *part = xstrndup(start, (size_t)(p - start));
                rtrim(part);
                IRItem *it = ir_push(IR_WORD, file, line);
                it->expr = part;
                if (*p == ',') p++;
                p = (char *)skip_ws(p);
            }
            return;
        }
        if (ieq_prefix(s, ".str")) {
            char *p = (char *)skip_ws(s + 4);
            if (*p != '"') fail_at(file, line, "expected '\"' after .str");
            p++;
            while (*p && *p != '"') {
                unsigned char ch;
                if (*p == '\\') {
                    p++;
                    switch (*p++) {
                        case 'n': ch = '\n'; break;
                        case 'r': ch = '\r'; break;
                        case 't': ch = '\t'; break;
                        case '0': ch = '\0'; break;
                        case '\\': ch = '\\'; break;
                        case '"': ch = '"'; break;
                        default: fail_at(file, line, "unknown escape in .str"); ch = 0;
                    }
                } else {
                    ch = (unsigned char)*p++;
                }
                IRItem *it = ir_push(IR_WORD, file, line);
                char buf[8];
                snprintf(buf, sizeof(buf), "%u", (unsigned)ch);
                it->expr = xstrdup(buf);
            }
            if (*p != '"') fail_at(file, line, "unterminated string literal");
            return;
        }
        if (ieq_prefix(s, ".include")) {
            if (depth > 32) fail_at(file, line, "include recursion limit exceeded");
            char *p = (char *)skip_ws(s + 8);
            if (*p != '"') fail_at(file, line, "expected '\"' after .include");
            p++;
            char *end = strchr(p, '"');
            if (!end) fail_at(file, line, "unterminated .include path");
            char *rel = xstrndup(p, (size_t)(end - p));
            char *full = join_dir(file, rel);
            char *content = read_file_all(full);
            if (!content) {
                content = read_file_all(rel);
                if (!content) fail_msg(file, line, "cannot open include file", rel);
                free(full);
                full = xstrdup(rel);
            }
            free(rel);
            process_source(content, full, 1, depth + 1);
            free(content);
            free(full);
            return;
        }
    }

    /* Check macro invocation */
    if (isalpha((unsigned char)*s) || *s == '_') {
        char *p = s;
        while (is_ident_char(*p)) p++;
        char *name = xstrndup(s, (size_t)(p - s));
        Macro *m = macro_find(name);
        free(name);
        if (m) {
            if (depth > 64) fail_at(file, line, "macro recursion limit exceeded");
            char *args_str = (char *)skip_ws(p);
            char **args = NULL;
            size_t arg_count = 0;
            if (*args_str) {
                char *ap = args_str;
                while (*ap) {
                    char *start = ap;
                    int paren = 0;
                    while (*ap && (*ap != ',' || paren != 0)) {
                        if (*ap == '(') paren++;
                        else if (*ap == ')') paren--;
                        ap++;
                    }
                    char *arg = xstrndup(start, (size_t)(ap - start));
                    rtrim(arg);
                    args = realloc(args, (arg_count + 1) * sizeof(char *));
                    args[arg_count++] = (char *)xstrdup(skip_ws(arg));
                    free(arg);
                    if (*ap == ',') ap++;
                    ap = (char *)skip_ws(ap);
                }
            }
            if (arg_count != m->param_count) {
                fail_msg(file, line, "macro argument count mismatch", m->name);
            }
            int uid = ++g_macro_uid;
            for (size_t i = 0; i < m->line_count; i++) {
                char *exp = expand_macro_line(m->lines[i], m, args, arg_count, uid);
                process_statement(exp, file, line, depth + 1);
                free(exp);
            }
            for (size_t i = 0; i < arg_count; i++) free(args[i]);
            free(args);
            return;
        }
    }

    /* Instruction or raw word */
    int dir = 0, swi = 0, auto_size = 0;
    int pos = find_arrow(s, &dir, &swi, &auto_size);
    if (pos < 0) {
        IRItem *it = ir_push(IR_WORD, file, line);
        it->expr = xstrdup(s);
        return;
    }

    char *left = xstrndup(s, (size_t)pos);
    rtrim(left);
    char *right = xstrdup(skip_ws(s + pos + 2));
    rtrim(right);

    uint8_t lit = 0;
    char *src_raw = NULL, *dst_raw = NULL;

    if (dir == 1) {
        char *lp = (char *)skip_ws(left);
        if (*lp == '#') { lit = 1; lp++; }
        else if (*lp == '@') { lit = 0; lp++; }
        src_raw = lp;
        dst_raw = right;
    } else {
        char *rp = (char *)skip_ws(right);
        if (*rp == '#') { lit = 1; rp++; }
        else if (*rp == '@') { lit = 0; rp++; }
        dst_raw = left;
        src_raw = rp;
    }

    IRItem *it = ir_push(IR_INSTR, file, line);
    it->lit = lit;
    it->auto_size = auto_size;
    it->swi = swi;
    parse_operand_str(src_raw, file, line, &it->srs, &it->src_expr);
    parse_operand_str(dst_raw, file, line, &it->drs, &it->dst_expr);
    free(left);
    free(right);
}

static void process_source(char *src, const char *file, int base_line, int depth) {
    char *p = src;
    int line = base_line;
    Macro *cur_macro = NULL;

    while (*p) {
        char *eol = strchr(p, '\n');
        if (eol) *eol = '\0';
        strip_comment(p);
        char *s = (char *)skip_ws(p);
        rtrim(s);

        if (cur_macro) {
            if (ieq_prefix(s, ".endm")) {
                cur_macro = NULL;
            } else if (*s != '\0') {
                macro_add_line(cur_macro, s);
            }
        } else if (ieq_prefix(s, ".macro")) {
            char *mp = (char *)skip_ws(s + 6);
            char *ns = mp;
            while (is_ident_char(*mp)) mp++;
            if (mp == ns) fail_at(file, line, "expected macro name");
            char *name = xstrndup(ns, (size_t)(mp - ns));
            cur_macro = macro_create(name);
            free(name);
            mp = (char *)skip_ws(mp);
            while (*mp) {
                char *ps = mp;
                while (is_ident_char(*mp)) mp++;
                if (mp > ps) {
                    cur_macro->params = realloc(cur_macro->params, (cur_macro->param_count + 1) * sizeof(char *));
                    cur_macro->params[cur_macro->param_count++] = xstrndup(ps, (size_t)(mp - ps));
                }
                mp = (char *)skip_ws(mp);
                if (*mp == ',') mp = (char *)skip_ws(mp + 1);
                else if (*mp) fail_at(file, line, "expected ',' in macro parameter list");
            }
        } else {
            /* Split on ';' outside quotes */
            char *sp = s;
            while (*sp) {
                char *start = sp;
                int in_str = 0;
                while (*sp && (*sp != ';' || in_str)) {
                    if (*sp == '"' && (sp == start || sp[-1] != '\\')) in_str = !in_str;
                    sp++;
                }
                char saved = *sp;
                *sp = '\0';
                process_statement(start, file, line, depth);
                if (saved == ';') sp++;
            }
        }

        if (!eol) break;
        p = eol + 1;
        line++;
    }

    if (cur_macro) fail_at(file, line, "unterminated .macro (missing .endm)");
}

/* -------------------------------------------------------------------------- */
/* Optimizing Assembler Passes (-O)                                           */
/* -------------------------------------------------------------------------- */

static int g_stat_nop = 0, g_stat_fold = 0, g_stat_pushpop = 0;
static int g_stat_alu = 0, g_stat_dead = 0, g_stat_jnext = 0, g_stat_iprel = 0;
static int g_stat_fwd = 0, g_stat_regadd = 0, g_stat_jthread = 0;

static int try_eval_const(const char *expr, const IRItem *it, int64_t *out_val) {
    int ud = 0;
    int64_t v = eval_expr(expr, it->file, it->line, 0, it->scope, 1, &ud);
    if (ud) return 0;
    if (strchr(expr, '$')) return 0;
    *out_val = v;
    return 1;
}

static int is_reg_id(int64_t v) { return v >= 1 && v <= 6; }

static int instr_reads_reg(const IRItem *it, int r) {
    uint8_t sel = (uint8_t)((~r) & 7);
    if (it->srs == sel || it->drs == sel) return 1;
    int64_t sv = 0;
    if (it->lit && it->srs == 0 && try_eval_const(it->src_expr, it, &sv)) {
        if (sv == r) return 1;
        if (sv == 7 && (r == 4 || r == 5 || r == 6)) return 1; /* SW reads RA,RB,RC */
    }
    return 0;
}

static size_t next_live(size_t i) {
    for (size_t k = i + 1; k < g_ir_count; k++) {
        if (!g_ir[k].dead) return k;
    }
    return g_ir_count;
}

/* Prove register r (4..6) is dead after index `after_idx` within current basic block */
static int reg_is_dead_after(size_t after_idx, int r) {
    for (size_t k = next_live(after_idx); k < g_ir_count; k = next_live(k)) {
        IRItem *it = &g_ir[k];
        if (it->kind != IR_INSTR) return 0; /* label/org/word ends basic block */
        if (instr_reads_reg(it, r)) return 0;
        int64_t dv = 0;
        if (it->drs == 0 && try_eval_const(it->dst_expr, it, &dv)) {
            if (dv == r) return 1; /* overwritten before any read! */
            if (dv == 0) return 0; /* branch/call ends basic block */
        }
    }
    return 0;
}

/* Resolve label name with item's scope */
static char *resolve_item_label(const char *raw, const char *scope) {
    if (raw[0] == '.' && scope && scope[0]) {
        size_t n = strlen(scope) + strlen(raw) + 1;
        char *full = malloc(n);
        snprintf(full, n, "%s%s", scope, raw);
        return full;
    }
    return xstrdup(raw);
}

static int g_lbl_ir_head[SYM_HASH_BUCKETS];

/* Jump-threading: if label L1 is immediately followed by an unconditional `L2 ~> IP`
 * (NOT a CALL, which would have a live instruction immediately following it!), return L2 */
static const char *find_jump_thread_target(const char *label_name) {
    int b = sym_hash_str(label_name);
    for (int idx = g_lbl_ir_head[b]; idx >= 0; idx = g_ir[idx].next_lbl_hash) {
        size_t i = (size_t)idx;
        if (g_ir[i].dead || g_ir[i].kind != IR_LABEL) continue;
        if (strcmp(g_ir[i].label, label_name) != 0) continue;
        size_t j = next_live(i);
        if (j >= g_ir_count || g_ir[j].kind != IR_INSTR) return NULL;
        size_t after = next_live(j);
        if (after < g_ir_count && g_ir[after].kind == IR_INSTR) return NULL; /* CALL, not JMP! */
        IRItem *jmp = &g_ir[j];
        int64_t dv = 0;
        if (jmp->lit == 0 && jmp->drs == 0 && jmp->srs == 0 &&
            try_eval_const(jmp->dst_expr, jmp, &dv) && dv == 0 &&
            jmp->src_expr[0] == '_' && jmp->src_expr[1] == 'L') {
            if (strcmp(jmp->src_expr, label_name) != 0) return jmp->src_expr;
        }
        return NULL;
    }
    return NULL;
}

static void optimize_ir(void) {
    for (int b = 0; b < SYM_HASH_BUCKETS; b++) g_lbl_ir_head[b] = -1;
    for (size_t i = 0; i < g_ir_count; i++) {
        if (!g_ir[i].dead && g_ir[i].kind == IR_LABEL && g_ir[i].label) {
            int b = sym_hash_str(g_ir[i].label);
            g_ir[i].next_lbl_hash = g_lbl_ir_head[b];
            g_lbl_ir_head[b] = (int)i;
        }
    }
    int changed = 1;
    while (changed) {
        changed = 0;

        /* Track ALU_A (16) and ALU_B (17) known constant literals per basic block */
        int     alu_a_valid = 0, alu_b_valid = 0;
        int64_t alu_a_val = 0,   alu_b_val = 0;

        for (size_t i = 0; i < g_ir_count; i++) {
            IRItem *it = &g_ir[i];
            if (it->dead) continue;
            if (it->kind != IR_INSTR) {
                alu_a_valid = alu_b_valid = 0;
                continue;
            }

            int64_t dv = 0, sv = 0;
            int has_d = try_eval_const(it->dst_expr, it, &dv);
            int has_s = try_eval_const(it->src_expr, it, &sv);

            /* Pass 1: Self-move (#r ~> r) and zero-offset (r+0 ~> r) elimination */
            if (it->drs == 0 && has_d && is_reg_id(dv)) {
                if (it->lit == 1 && it->srs == 0 && has_s && sv == dv) {
                    it->dead = 1; g_stat_nop++; changed = 1; continue;
                }
                if (it->lit == 0 && it->srs == (uint8_t)((~dv) & 7) && has_s && sv == 0) {
                    it->dead = 1; g_stat_nop++; changed = 1; continue;
                }
            }

            /* Pass 4 (-O2 only): Redundant constant load into ALU_A (16) or ALU_B (17) */
            if (g_opt >= 2) {
                if (it->drs == 0 && has_d && (dv == 16 || dv == 17)) {
                    if (it->lit == 0 && it->srs == 0 && has_s) {
                        if (dv == 16 && alu_a_valid && alu_a_val == sv) {
                            it->dead = 1; g_stat_alu++; changed = 1; continue;
                        }
                        if (dv == 17 && alu_b_valid && alu_b_val == sv) {
                            it->dead = 1; g_stat_alu++; changed = 1; continue;
                        }
                        if (dv == 16) { alu_a_valid = 1; alu_a_val = sv; }
                        else          { alu_b_valid = 1; alu_b_val = sv; }
                    } else {
                        if (dv == 16) alu_a_valid = 0;
                        else          alu_b_valid = 0;
                    }
                } else if (it->drs == 0 && has_d && dv == 0) {
                    alu_a_valid = alu_b_valid = 0;
                } else if (it->drs != 0 && it->drs != ((~2) & 7) && it->drs != ((~3) & 7)) {
                    alu_a_valid = alu_b_valid = 0;
                }
            }

            /* Pass 6a: Jump to immediately following label (skip if target reads RP!) */
            if (it->lit == 0 && it->drs == 0 && it->srs == 0 && has_d && dv == 0) {
                size_t j = next_live(i);
                if (j < g_ir_count && g_ir[j].kind == IR_LABEL) {
                    size_t after = next_live(j);
                    int reads_rp = (after < g_ir_count && g_ir[after].kind == IR_INSTR &&
                                    instr_reads_reg(&g_ir[after], 1));
                    if (!reads_rp) {
                        char *tgt = NULL;
                        if (it->src_expr[0] == '.' && it->scope && it->scope[0]) {
                            size_t n = strlen(it->scope) + strlen(it->src_expr) + 1;
                            tgt = malloc(n);
                            snprintf(tgt, n, "%s%s", it->scope, it->src_expr);
                        } else {
                            tgt = xstrdup(it->src_expr);
                        }
                        int match = (strcmp(tgt, g_ir[j].label) == 0);
                        free(tgt);
                        if (match) {
                            it->dead = 1; g_stat_jnext++; changed = 1; continue;
                        }
                    }
                }
            }

            /* Pass 6c: Jump-threading (L1 ~> IP/RA/RB where L1: JMP L2  ==>  L2 ~> IP/RA/RB) */
            if (it->lit == 0 && it->drs == 0 && it->srs == 0 && has_d && (dv == 0 || dv == 4 || dv == 5) &&
                (isalpha((unsigned char)it->src_expr[0]) || it->src_expr[0] == '_')) {
                char *lbl = resolve_item_label(it->src_expr, it->scope);
                const char *th = find_jump_thread_target(lbl);
                if (th && strcmp(th, lbl) != 0) {
                    free(it->src_expr);
                    it->src_expr = xstrdup(th);
                    g_stat_jthread++; changed = 1;
                    free(lbl);
                    continue;
                }
                free(lbl);
            }

            /* Lookahead passes within the same basic block */
            size_t j = next_live(i);
            if (j >= g_ir_count || g_ir[j].kind != IR_INSTR) continue;
            IRItem *nx = &g_ir[j];
            int64_t ndv = 0, nsv = 0;
            int nhas_d = try_eval_const(nx->dst_expr, nx, &ndv);
            int nhas_s = try_eval_const(nx->src_expr, nx, &nsv);

            /* Pass 2: Register offset folding: r+a ~> r ; r+b ~> r  ==>  r+(a+b) ~> r */
            if (it->lit == 0 && it->drs == 0 && has_d && is_reg_id(dv) &&
                it->srs == (uint8_t)((~dv) & 7) && has_s &&
                nx->lit == 0 && nx->drs == 0 && nhas_d && ndv == dv &&
                nx->srs == (uint8_t)((~dv) & 7) && nhas_s) {
                int src_bits = (g_bits == 32) ? 12 : 32;
                int64_t sum = sv + nsv;
                if (sum == 0 || it->auto_size || !it->swi || fits_signed(sum, src_bits)) {
                    if (sum == 0) {
                        it->dead = 1; nx->dead = 1;
                    } else {
                        char buf[32];
                        snprintf(buf, sizeof(buf), "%lld", (long long)sum);
                        free(it->src_expr);
                        it->src_expr = xstrdup(buf);
                        nx->dead = 1;
                    }
                    g_stat_fold++; changed = 1; continue;
                }
            }

            /* Pass 5: Dead register write (r overwritten immediately without being read) */
            if (it->drs == 0 && has_d && is_reg_id(dv) &&
                (!it->lit || (it->srs == 0 && has_s && sv < 8)) &&
                nx->drs == 0 && nhas_d && ndv == dv && !instr_reads_reg(nx, (int)dv)) {
                it->dead = 1; g_stat_dead++; changed = 1; continue;
            }

            /* Pass 5b: Dead-register copy forwarding: X ~> r ; #r ~> Y (r dead after) ==> X ~> Y */
            if (it->drs == 0 && has_d && dv >= 4 && dv <= 6 &&
                nx->lit == 1 && nx->srs == 0 && nhas_s && nsv == dv &&
                nx->drs != (uint8_t)((~dv) & 7) &&
                !(nx->drs == 0 && nhas_d && ndv == dv) &&
                reg_is_dead_after(j, (int)dv)) {
                it->drs = nx->drs;
                free(it->dst_expr);
                it->dst_expr = xstrdup(nx->dst_expr);
                if (!nx->swi) it->swi = 0;
                if (nx->auto_size) it->auto_size = 1;
                nx->dead = 1;
                g_stat_fwd++; changed = 1; continue;
            }

            /* Pass 4b (-O2): #r ~> ALU_A ; C ~> ALU_B ; #ALU_ADD/SUB ~> Y  ==>  r +/- C ~> Y */
            if (g_opt >= 2 && it->lit == 1 && it->drs == 0 && it->srs == 0 &&
                has_d && dv == 16 && has_s && is_reg_id(sv) &&
                nx->lit == 0 && nx->drs == 0 && nx->srs == 0 && nhas_d && ndv == 17 && nhas_s) {
                size_t k = next_live(j);
                if (k < g_ir_count && g_ir[k].kind == IR_INSTR) {
                    IRItem *i2 = &g_ir[k];
                    int64_t s2 = 0;
                    if (i2->lit == 1 && i2->srs == 0 && try_eval_const(i2->src_expr, i2, &s2) &&
                        (s2 == 20 || s2 == 21)) {
                        int64_t off = (s2 == 20) ? nsv : -nsv;
                        int src_bits = (g_bits == 32) ? 12 : 32;
                        if (i2->auto_size || !i2->swi || fits_signed(off, src_bits)) {
                            char buf[32];
                            snprintf(buf, sizeof(buf), "%lld", (long long)off);
                            i2->lit = 0;
                            i2->srs = (uint8_t)((~sv) & 7);
                            free(i2->src_expr);
                            i2->src_expr = xstrdup(buf);
                            it->dead = 1; nx->dead = 1;
                            g_stat_regadd++; changed = 1; continue;
                        }
                    }
                }
            }

            /* Pass 3: PUSH X ; POP Y  ==>  X ~> Y */
            if (it->lit == 0 && it->drs == 0 && has_d && dv == 2 &&
                it->srs == (uint8_t)((~2) & 7) && has_s && sv == -1) {
                size_t k = next_live(j);
                size_t l = (k < g_ir_count) ? next_live(k) : g_ir_count;
                if (k < g_ir_count && l < g_ir_count &&
                    g_ir[k].kind == IR_INSTR && g_ir[l].kind == IR_INSTR) {
                    IRItem *i1 = nx, *i2 = &g_ir[k], *i3 = &g_ir[l];
                    int64_t d1 = 0, s2 = 0, d3 = 0, s3 = 0;
                    if (i1->drs == (uint8_t)((~2) & 7) && try_eval_const(i1->dst_expr, i1, &d1) && d1 == 0 &&
                        !instr_reads_reg(i1, 2) &&
                        i2->lit == 1 && i2->srs == (uint8_t)((~2) & 7) && try_eval_const(i2->src_expr, i2, &s2) && s2 == 0 &&
                        !(i2->drs == 0 && try_eval_const(i2->dst_expr, i2, &d3) && d3 == 2) &&
                        i2->drs != (uint8_t)((~2) & 7) &&
                        i3->lit == 0 && i3->drs == 0 && try_eval_const(i3->dst_expr, i3, &d3) && d3 == 2 &&
                        i3->srs == (uint8_t)((~2) & 7) && try_eval_const(i3->src_expr, i3, &s3) && s3 == 1) {
                        i1->drs = i2->drs;
                        free(i1->dst_expr);
                        i1->dst_expr = xstrdup(i2->dst_expr);
                        if (!i2->swi) i1->swi = 0;
                        if (i2->auto_size) i1->auto_size = 1;
                        it->dead = 1; i2->dead = 1; i3->dead = 1;
                        g_stat_pushpop++; changed = 1; continue;
                    }
                }
            }
        }
    }
}

/* -------------------------------------------------------------------------- */
/* Relaxation & Code Emission                                                 */
/* -------------------------------------------------------------------------- */

#ifdef MAYN_SHRAM_DAEMON
int g_sh_out_len;
#endif

static void emit_cell(FILE *out, uint64_t cell) {
#ifdef MAYN_SHRAM_DAEMON
    (void)out;
    poke(CC_OUT_BASE + g_sh_out_len, cell);
    g_sh_out_len++;
#else
#ifdef __MAYN_MEX2__
    if (!out) return;
    uint64_t w = (g_bits == 32) ? (cell & 0xFFFFFFFF) : cell;
    if (fwrite(&w, 1, 1, out) != 1) { perror("fwrite"); exit(1); }
#else
    if (!out) return;
    if (g_bits == 32) {
        uint32_t be = bswap32_be((uint32_t)cell);
        if (fwrite(&be, sizeof(uint32_t), 1, out) != 1) { perror("fwrite"); exit(1); }
    } else {
        uint64_t be = bswap64_be(cell);
        if (fwrite(&be, sizeof(uint64_t), 1, out) != 1) { perror("fwrite"); exit(1); }
    }
#endif
#endif
}

static int is_pure_label_ref(const IRItem *it) {
    const char *s = skip_ws(it->src_expr);
    if (!isalpha((unsigned char)*s) && *s != '_' && *s != '.') return 0;
    const char *p = s;
    while (is_ident_char(*p)) p++;
    p = skip_ws(p);
    if (*p != '\0') return 0;
    char *raw = xstrndup(s, (size_t)(p - s));
    rtrim(raw);
    char *full = NULL;
    if (raw[0] == '.' && it->scope && it->scope[0]) {
        size_t n = strlen(it->scope) + strlen(raw) + 1;
        full = malloc(n);
        snprintf(full, n, "%s%s", it->scope, raw);
    } else {
        full = xstrdup(raw);
    }
    Symbol *sym = sym_find(full);
    if (!sym) sym = sym_find(raw);
    int res = (sym && sym->is_label);
    free(raw);
    free(full);
    return res;
}

static void relax(void) {
    int dst_bits = (g_bits == 32) ? 12 : 24;
    int src_bits = (g_bits == 32) ? 12 : 32;

    for (int iter = 0; iter < 64; iter++) {
        int changed = 0;
        int64_t addr = 0;

        for (size_t i = 0; i < g_ir_count; i++) {
            IRItem *it = &g_ir[i];
            if (it->dead) continue;
            it->addr = addr;

            switch (it->kind) {
                case IR_LABEL: {
                    Symbol *s = sym_find(it->label);
                    if (!s || !s->defined || s->val != addr) {
                        sym_set(it->label, addr, 1, it->file, it->line);
                        changed = 1;
                    }
                    break;
                }
                case IR_ORG: {
                    int64_t target = eval_expr(it->expr, it->file, it->line, addr, it->scope, 0, NULL);
                    if (target < addr) fail_at(it->file, it->line, ".org cannot move backward");
                    it->val = target;
                    addr = target;
                    break;
                }
                case IR_SPACE: {
                    int64_t n = eval_expr(it->expr, it->file, it->line, addr, it->scope, 0, NULL);
                    if (n < 0) fail_at(it->file, it->line, ".space size must be non-negative");
                    it->val = n;
                    addr += n;
                    break;
                }
                case IR_WORD:
                    addr += 1;
                    break;
                case IR_INSTR: {
                    if (it->auto_size && it->swi) {
                        int ud = 0, us = 0, rd = 0, rs = 0;
                        int64_t dv = eval_expr_reloc(it->dst_expr, it->file, it->line, addr, it->scope, 1, &ud, &rd, NULL);
                        int64_t sv = eval_expr_reloc(it->src_expr, it->file, it->line, addr, it->scope, 1, &us, &rs, NULL);
                        if (g_obj_mode && g_bits == 64 && !g_wide_relocs && (ud || us || rd || rs)) {
                            int dst_fits = it->drs == 0 ? fits_unsigned(dv, dst_bits) : fits_signed(dv, dst_bits);
                            int src_fits = (it->srs == 0 && it->lit) ? fits_unsigned(sv, src_bits) : fits_signed(sv, src_bits);
                            if (!rd && !ud && !dst_fits) { it->swi = 0; changed = 1; }
                            if (!rs && !us && !src_fits) { it->swi = 0; changed = 1; }
                        } else if (g_obj_mode && (ud || us || rd)) {
                            /* External or relocatable dst must be a 2-word DWI */
                            it->ip_rel_opt = 0;
                            it->swi = 0;
                            changed = 1;
                        } else if (g_obj_mode && rs) {
                            /* Local section-relative src: keep SWI only via position-independent IP-relative */
                            int64_t delta = sv - addr;
                            if (g_opt && it->lit == 0 && (it->srs == 0 || it->ip_rel_opt) &&
                                (it->drs == 0 ? fits_unsigned(dv, dst_bits) : fits_signed(dv, dst_bits)) &&
                                fits_signed(delta, src_bits) &&
                                is_pure_label_ref(it)) {
                                if (!it->ip_rel_opt) {
                                    it->ip_rel_opt = 1;
                                    it->srs = 7;
                                    g_stat_iprel++;
                                }
                            } else {
                                it->ip_rel_opt = 0;
                                it->srs = 0;
                                it->swi = 0;
                                changed = 1;
                            }
                        } else if (!ud && !us) {
                            int dst_fits = it->drs == 0 ? fits_unsigned(dv, dst_bits) : fits_signed(dv, dst_bits);
                            int src_fits = (it->srs == 0 && it->lit)
                                         ? fits_unsigned(sv, src_bits) : fits_signed(sv, src_bits);
                            if (it->ip_rel_opt) {
                                int64_t delta = sv - addr;
                                if (!dst_fits || !fits_signed(delta, src_bits)) {
                                    it->ip_rel_opt = 0;
                                    it->srs = 0;
                                    it->swi = 0;
                                    changed = 1;
                                }
                            } else if (!dst_fits || !src_fits) {
                                int64_t delta = sv - addr;
                                if (g_opt && it->lit == 0 && it->srs == 0 &&
                                    dst_fits && fits_signed(delta, src_bits) &&
                                    is_pure_label_ref(it)) {
                                    it->ip_rel_opt = 1;
                                    it->srs = 7; /* (~0)&7 = IP-relative */
                                    g_stat_iprel++;
                                } else {
                                    it->swi = 0;
                                    changed = 1;
                                }
                            }
                        }
                    }
                    addr += it->swi ? 1 : 2;
                    break;
                }
            }
        }
        if (!changed) break;
    }

    /* Final resolution pass (allow undefined externals only in -c object mode) */
    for (size_t i = 0; i < g_ir_count; i++) {
        IRItem *it = &g_ir[i];
        if (it->dead) continue;
        if (it->kind == IR_WORD) {
            it->val = eval_expr(it->expr, it->file, it->line, it->addr, it->scope, g_obj_mode, NULL);
        } else if (it->kind == IR_INSTR) {
            it->dst_val = eval_expr(it->dst_expr, it->file, it->line, it->addr, it->scope, g_obj_mode, NULL);
            it->src_val = eval_expr(it->src_expr, it->file, it->line, it->addr, it->scope, g_obj_mode, NULL);
            if (it->ip_rel_opt) {
                it->src_val -= it->addr;
            }
            if (it->swi) {
                if (!(it->drs == 0 ? fits_unsigned(it->dst_val, dst_bits)
                                   : fits_signed(it->dst_val, dst_bits))) {
                    fail_at(it->file, it->line, "destination operand overflows single-word instruction (use => / <= or ~> / <~)");
                }
                if (!((it->srs == 0 && it->lit)
                      ? fits_unsigned(it->src_val, src_bits)
                      : fits_signed(it->src_val, src_bits))) {
                    fail_at(it->file, it->line, "source operand overflows single-word instruction (use => / <= or ~> / <~)");
                }
            }
        }
    }
}

/* ---- MOBJ v2 Relocatable Object Emission (-c) ---- */
static void emit_name8(FILE *out, const char *name) {
    char buf[32];
    memset(buf, 0, sizeof(buf));
    strncpy(buf, name, 31);
    for (int i = 0; i < 8; i++) {
        uint64_t w = ((uint64_t)(unsigned char)buf[i * 4 + 0] << 24) |
                     ((uint64_t)(unsigned char)buf[i * 4 + 1] << 16) |
                     ((uint64_t)(unsigned char)buf[i * 4 + 2] << 8)  |
                     ((uint64_t)(unsigned char)buf[i * 4 + 3]);
        emit_cell(out, w);
    }
}

typedef struct {
    char   *name;
    int64_t patch_idx;
    int     type;
    int64_t addend;
} ObjReloc;

static int is_exported_sym(const Symbol *s) {
    if (!s->is_label || !s->defined || s->is_local) return 0;
    if (strncmp(s->name, "_L", 2) == 0 && isdigit((unsigned char)s->name[2])) return 0;
    if (strncmp(s->name, "_str_", 5) == 0) return 0;
    if (strchr(s->name, '.') != NULL) return 0;
    return 1;
}

static uint64_t *g_mobj_code = NULL;
static size_t    g_mobj_ncode = 0, g_mobj_cap_code = 0;
static ObjReloc *g_mobj_relocs = NULL;
static size_t    g_mobj_nrelocs = 0, g_mobj_cap_relocs = 0;

static void mobj_push_code(uint64_t v) {
    if (g_mobj_ncode == g_mobj_cap_code) {
        g_mobj_cap_code = g_mobj_cap_code ? g_mobj_cap_code * 2 : 256;
        g_mobj_code = realloc(g_mobj_code, g_mobj_cap_code * sizeof(uint64_t));
        if (!g_mobj_code) { perror("object code allocation"); exit(1); }
    }
    g_mobj_code[g_mobj_ncode++] = v;
}

static void mobj_push_reloc(const char *nm, int64_t pidx, int rtype, int64_t add) {
    if (g_mobj_nrelocs == g_mobj_cap_relocs) {
        g_mobj_cap_relocs = g_mobj_cap_relocs ? g_mobj_cap_relocs * 2 : 64;
        g_mobj_relocs = realloc(g_mobj_relocs, g_mobj_cap_relocs * sizeof(ObjReloc));
        if (!g_mobj_relocs) { perror("object relocation allocation"); exit(1); }
    }
    g_mobj_relocs[g_mobj_nrelocs].name = xstrdup(nm);
    g_mobj_relocs[g_mobj_nrelocs].patch_idx = pidx;
    g_mobj_relocs[g_mobj_nrelocs].type = rtype;
    g_mobj_relocs[g_mobj_nrelocs].addend = add;
    g_mobj_nrelocs++;
}

static void emit_mobj(FILE *out) {
    g_mobj_code = NULL; g_mobj_ncode = 0; g_mobj_cap_code = 0;
    g_mobj_relocs = NULL; g_mobj_nrelocs = 0; g_mobj_cap_relocs = 0;

    for (size_t i = 0; i < g_ir_count; i++) {
        IRItem *it = &g_ir[i];
        if (it->dead) continue;
        switch (it->kind) {
            case IR_LABEL: break;
            case IR_ORG:
                while ((int64_t)g_mobj_ncode < it->val) mobj_push_code(0);
                break;
            case IR_SPACE:
                for (int64_t k = 0; k < it->val; k++) mobj_push_code(0);
                break;
            case IR_WORD: {
                int hr = 0; char rsym[64];
                int64_t v = eval_expr_reloc(it->expr, it->file, it->line, it->addr, it->scope, 1, NULL, &hr, rsym);
                if (hr) mobj_push_reloc(rsym, (int64_t)g_mobj_ncode, 1, v);
                mobj_push_code(hr ? 0 : (uint64_t)v);
                break;
            }
            case IR_INSTR: {
                int hrd = 0, hrs = 0;
                char rdsym[64], rssym[64];
                int64_t dv = eval_expr_reloc(it->dst_expr, it->file, it->line, it->addr, it->scope, 1, NULL, &hrd, rdsym);
                int64_t sv = eval_expr_reloc(it->src_expr, it->file, it->line, it->addr, it->scope, 1, NULL, &hrs, rssym);
                if (it->ip_rel_opt) {
                    sv -= it->addr;
                    hrs = 0; /* IP-relative local delta is position-independent! */
                }
                if (it->swi && g_bits == 64) {
                    if (hrd) mobj_push_reloc(rdsym, (int64_t)g_mobj_ncode, 4, dv); /* RELOC_SWI64_DST */
                    if (hrs) mobj_push_reloc(rssym, (int64_t)g_mobj_ncode, 3, sv); /* RELOC_SWI64_SRC */
                } else {
                    if (hrd) mobj_push_reloc(rdsym, (int64_t)g_mobj_ncode, 2, dv);
                    if (hrs) mobj_push_reloc(rssym, (int64_t)g_mobj_ncode + 1, 1, sv);
                }
                int64_t emit_dv = hrd ? 0 : dv;
                int64_t emit_sv = hrs ? 0 : sv;
                if (g_bits == 32) {
                    uint32_t hdr = ((uint32_t)(it->swi & 1) << 31) |
                                   ((uint32_t)(it->drs & 7) << 28) |
                                   ((uint32_t)(it->srs & 7) << 25) |
                                   ((uint32_t)(it->lit & 1) << 24);
                    if (it->swi) {
                        mobj_push_code(hdr | (((uint32_t)emit_dv & 0xFFFU) << 12) | ((uint32_t)emit_sv & 0xFFFU));
                    } else {
                        mobj_push_code(hdr | ((uint32_t)emit_dv & 0xFFFFFFU));
                        mobj_push_code((uint32_t)emit_sv);
                    }
                } else {
                    uint64_t hdr = ((uint64_t)(it->swi & 1) << 63) |
                                   ((uint64_t)(it->drs & 7) << 60) |
                                   ((uint64_t)(it->srs & 7) << 57) |
                                   ((uint64_t)(it->lit & 1) << 56);
                    if (it->swi) {
                        mobj_push_code(hdr | (((uint64_t)emit_dv & 0xFFFFFFULL) << 32) | ((uint64_t)emit_sv & 0xFFFFFFFFULL));
                    } else {
                        mobj_push_code(hdr | ((uint64_t)emit_dv & 0x00FFFFFFFFFFFFFFULL));
                        mobj_push_code((uint64_t)emit_sv);
                    }
                }
                break;
            }
        }
    }

    size_t n_syms = 0;
    for (size_t i = 0; i < g_sym_count; i++) if (is_exported_sym(&g_syms[i])) n_syms++;

    /* MOBJ v2 Header */
    emit_cell(out, 0x4D4F424AULL); /* "MOBJ" */
    emit_cell(out, (uint64_t)g_bits);
    emit_cell(out, (uint64_t)g_mobj_ncode);
    emit_cell(out, (uint64_t)n_syms);
    emit_cell(out, (uint64_t)g_mobj_nrelocs);
    emit_cell(out, 2ULL); /* MOBJ v2 */

    for (size_t i = 0; i < g_mobj_ncode; i++) emit_cell(out, g_mobj_code[i]);
    for (size_t i = 0; i < g_sym_count; i++) {
        if (!is_exported_sym(&g_syms[i])) continue;
        emit_name8(out, g_syms[i].name);
        emit_cell(out, (uint64_t)g_syms[i].val);
    }
    for (size_t i = 0; i < g_mobj_nrelocs; i++) {
        emit_name8(out, g_mobj_relocs[i].name);
        emit_cell(out, (uint64_t)g_mobj_relocs[i].patch_idx);
        emit_cell(out, (uint64_t)g_mobj_relocs[i].type);
        emit_cell(out, (uint64_t)g_mobj_relocs[i].addend);
    }

    free(g_mobj_code);
    for (size_t i = 0; i < g_mobj_nrelocs; i++) free(g_mobj_relocs[i].name);
    free(g_mobj_relocs);
}

static int64_t emit_all(FILE *out) {
    int64_t addr = 0;
    int64_t emitted = 0;
    for (size_t i = 0; i < g_ir_count; i++) {
        IRItem *it = &g_ir[i];
        if (it->dead) continue;
        switch (it->kind) {
            case IR_LABEL:
                break;
            case IR_ORG:
                if (addr < it->val && addr < g_strip_org) {
                    addr = (it->val < g_strip_org) ? it->val : g_strip_org;
                }
                while (addr < it->val) { emit_cell(out, 0); emitted++; addr++; }
                break;
            case IR_SPACE:
                for (int64_t k = 0; k < it->val; k++) { if (addr >= g_strip_org) { emit_cell(out, 0); emitted++; } addr++; }
                break;
            case IR_WORD:
                if (addr >= g_strip_org) { emit_cell(out, (uint64_t)it->val); emitted++; }
                addr++;
                break;
            case IR_INSTR:
                if (g_bits == 32) {
                    uint32_t hdr = ((uint32_t)(it->swi & 1) << 31) |
                                   ((uint32_t)(it->drs & 7) << 28) |
                                   ((uint32_t)(it->srs & 7) << 25) |
                                   ((uint32_t)(it->lit & 1) << 24);
                    if (it->swi) {
                        uint32_t w = hdr | (((uint32_t)it->dst_val & 0xFFFU) << 12) | ((uint32_t)it->src_val & 0xFFFU);
                        if (addr >= g_strip_org) { emit_cell(out, w); emitted++; }
                        addr += 1;
                    } else {
                        if (addr >= g_strip_org) { emit_cell(out, hdr | ((uint32_t)it->dst_val & 0xFFFFFFU)); emitted++; }
                        if (addr + 1 >= g_strip_org) { emit_cell(out, (uint32_t)it->src_val); emitted++; }
                        addr += 2;
                    }
                } else {
                    uint64_t hdr = ((uint64_t)(it->swi & 1) << 63) |
                                   ((uint64_t)(it->drs & 7) << 60) |
                                   ((uint64_t)(it->srs & 7) << 57) |
                                   ((uint64_t)(it->lit & 1) << 56);
                    if (it->swi) {
                        uint64_t w = hdr | (((uint64_t)it->dst_val & 0xFFFFFFULL) << 32) | ((uint64_t)it->src_val & 0xFFFFFFFFULL);
                        if (addr >= g_strip_org) { emit_cell(out, w); emitted++; }
                        addr += 1;
                    } else {
                        if (addr >= g_strip_org) { emit_cell(out, hdr | ((uint64_t)it->dst_val & 0x00FFFFFFFFFFFFFFULL)); emitted++; }
                        if (addr + 1 >= g_strip_org) { emit_cell(out, (uint64_t)it->src_val); emitted++; }
                        addr += 2;
                    }
                }
                break;
        }
    }
    return emitted;
}

#ifndef MAYN_SHRAM_DAEMON
static void emit_symtab(const char *path) {
    FILE *f = fopen(path, "w");
    if (!f) { perror("fopen"); exit(1); }
    for (size_t i = 0; i < g_sym_count; i++) {
        if (g_syms[i].is_label) {
            fprintf(f, "0x%016llx %s\n", (unsigned long long)g_syms[i].val, g_syms[i].name);
        }
    }
    fclose(f);
}
#endif

int main(int argc, char **argv) {
#ifdef MAYN_SHRAM_DAEMON
    (void)argc; (void)argv;
    sh_libc_init();
    for (;;) {
        int magic = peek(CC_IPC_BASE);
        if (magic == 0xDEAD) halt();
        if (magic != AS_IPC_MAGIC) continue;
        sh_heap_reset();
        g_syms = NULL; g_sym_count = 0; g_sym_cap = 0; sym_hash_reset();
        g_macros = NULL; g_macro_count = 0; g_macro_cap = 0; g_macro_uid = 0;
        g_ir = NULL; g_ir_count = 0; g_ir_cap = 0;
        g_scope[0] = 0;
        g_sh_out_len = 0;
        g_bits      = peek(CC_IPC_BASE + 2);
        if (g_bits != 32 && g_bits != 64) g_bits = 64;
        g_opt       = peek(CC_IPC_BASE + 5);
        g_obj_mode  = peek(CC_IPC_BASE + 6);
        g_strip_org = peek(CC_IPC_BASE + 7);
        char *src = read_file_all("<shram>");
        process_source(src, "<shram>", 1, 0);
        if (g_opt) optimize_ir();
        relax();
        if (g_obj_mode) emit_mobj((FILE *)0);
        else emit_all((FILE *)0);
        poke(CC_IPC_BASE + 4, g_sh_out_len);
        poke(CC_IPC_BASE + 1, 0);
        poke(CC_IPC_BASE, 0);
    }
    return 0;
#else
#ifdef __MAYN_MEX2__
    sh_libc_init();
    argc = sh_sys3(24, 0, 0, 0);
    char *mex_av[16];
    for (int i = 0; i < argc && i < 16; i++) mex_av[i] = (char *)sh_sys3(25, i, 0, 0);
    argv = mex_av;
#endif
    const char *in_path = NULL;
    const char *out_path = "a.out";
    const char *sym_path = NULL;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-32") == 0) {
            g_bits = 32;
        } else if (strcmp(argv[i], "-64") == 0) {
            g_bits = 64;
        } else if (strcmp(argv[i], "--wide-relocs") == 0) {
            g_wide_relocs = 1;
        } else if (strcmp(argv[i], "-c") == 0) {
            g_obj_mode = 1;
        } else if (strcmp(argv[i], "-O") == 0 || strcmp(argv[i], "-O1") == 0) {
            g_opt = 1;
        } else if (strcmp(argv[i], "-O2") == 0) {
            g_opt = 2;
        } else if (strcmp(argv[i], "-O0") == 0) {
            g_opt = 0;
        } else if (strcmp(argv[i], "-v") == 0) {
            g_verb = 1;
        } else if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) {
            out_path = argv[++i];
        } else if (strcmp(argv[i], "-s") == 0 && i + 1 < argc) {
            sym_path = argv[++i];
        } else if (strcmp(argv[i], "--strip-org") == 0 && i + 1 < argc) {
            g_strip_org = strtoll(argv[++i], NULL, 0);
        } else if (argv[i][0] == '-') {
            fprintf(stderr, "Usage: %s [-32] [-c] [-O|-O0] [-v] [-o out.bin] [-s out.sym] <input.masm>\n", argv[0]);
            return 1;
        } else {
            in_path = argv[i];
        }
    }

    if (!in_path) {
        fprintf(stderr, "Usage: %s [-32] [-c] [-O|-O0] [-v] [-o out.bin] [-s out.sym] <input.masm>\n", argv[0]);
        return 1;
    }

    char *src = read_file_all(in_path);
    if (!src) fail_msg(in_path, 0, "cannot open input file", in_path);

#ifdef __MAYN_MEX2__
    /* Reserve the common case up front: growing a large IR requires both the
     * old and new arrays to fit simultaneously in the fixed-size process heap. */
    size_t source_lines = 4096;
    for (char *p = src; *p; p++) if (*p == '\n') source_lines++;
    if (source_lines > 8192) {
        source_lines *= 2;
        g_ir = malloc(source_lines * sizeof(IRItem));
        if (!g_ir) { perror("malloc"); exit(1); }
        g_ir_cap = source_lines;
    }
    int auto_mex2 = (!g_obj_mode && strstr(src, ".org") == NULL);
    int64_t mex_org = (g_bits == 32) ? 0x600000 : 0x6000000000000;
    if (auto_mex2) {
        if (strstr(src, ".include") == NULL) {
            char *bsoc = build_builtin_soc_masm();
            process_source(bsoc, "<soc>", 1, 0);
            free(bsoc);
        }
        char org_line[32];
        snprintf(org_line, sizeof(org_line), ".org 0x%x\n", (int)mex_org);
        process_source(org_line, "<org>", 1, 0);
        g_strip_org = mex_org;
    }
#endif

    process_source(src, in_path, 1, 0);
    free(src);

    if (g_opt) optimize_ir();

    relax();

    if (g_verb) {
        fprintf(stderr, "mayn_as -O%d stats: nop=%d fold=%d pushpop=%d alu_cse=%d regadd=%d fwd=%d dead=%d jnext=%d jthread=%d iprel=%d\n",
                g_opt, g_stat_nop, g_stat_fold, g_stat_pushpop, g_stat_alu, g_stat_regadd, g_stat_fwd, g_stat_dead, g_stat_jnext, g_stat_jthread, g_stat_iprel);
    }

    FILE *fout = fopen(out_path, "wb");
    if (!fout) { perror("fopen"); return 1; }
    if (g_obj_mode) {
        emit_mobj(fout);
    } else {
#ifdef __MAYN_MEX2__
        if (auto_mex2) {
            int64_t nwords = emit_all((FILE *)0);
            int64_t entry_off = 0;
            Symbol *es = sym_find("_mexe_entry");
            if (!es) es = sym_find("_start");
            if (!es) es = sym_find("main");
            if (es && es->defined && es->val >= mex_org) entry_off = es->val - mex_org;
            emit_cell(fout, 0x4D455832); /* MEXE_MAGIC_SH ("MEX2") */
            emit_cell(fout, (uint64_t)g_bits);
            emit_cell(fout, (uint64_t)entry_off);
            emit_cell(fout, (uint64_t)nwords);
        }
#endif
        emit_all(fout);
    }
    fclose(fout);

#ifndef MAYN_SHRAM_DAEMON
    if (sym_path) emit_symtab(sym_path);
#endif
    return 0;
#endif
}
