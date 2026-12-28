/*
 * mayn_cc — Optimizing C Compiler targeting MAYN64 & MAYN32
 *
 * Usage: mayn_cc [-O0|-O2] [-o out.masm] input.c   (default: -O2)
 *
 * Supported C features:
 *   - Preprocessor: #include "...", #define NAME val, #ifdef/#ifndef/#else/#endif
 *   - Types: int, char, short, long, unsigned, signed, const, static, void,
 *            pointers (*), 1D arrays (a[N], a[]={...}), struct, enum, typedef, sizeof
 *   - Member access: s.field, p->field (both lvalue and rvalue), struct arrays
 *   - Operators: + - * / % << >> & | ^ == != < <= > >= && || ! ~ unary- *p &x
 *                a[i] cond?a:b prefix/postfix ++/--
 *                = += -= *= /= %= <<= >>= &= |= ^=
 *   - Control flow: if/else, while, do-while, for, switch/case/default,
 *                   break, continue, return
 *   - Intrinsics: putc, getc, peek, poke, cycles, mux_map, halt
 *   - Optimizations (-O2): AST constant folding, algebraic & strength reduction,
 *     hoisted stack frames, direct-operand ALU chaining, branch fusion, peephole
 */

#ifndef __MAYN__
#include <ctype.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#else
#include "../include/libc/selfhost.h"
#ifndef __MAYN_MEX2__
#define MAYN_SHRAM_DAEMON 1
#endif
#endif

/* -------------------------------------------------------------------------- */
/* Error & String Buffer Helpers                                              */
/* -------------------------------------------------------------------------- */
static int opt_level = 2;
static int mexe_mode = 0;
static int mexe_used_div = 0;
static int src_line = 1;
static int cur_tok_line = 1;

static void die(const char *fmt, ...) {
    fprintf(stderr, "mayn_cc error (line %d): ", cur_tok_line ? cur_tok_line : src_line);
#ifdef __MAYN__
    char buf[128];
    int *ap = (int *)&fmt + 1;
    sh_vfmt(buf, sizeof(buf), fmt, ap);
    sh_puts_con(buf);
    putc('\n');
#else
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fprintf(stderr, "\n");
#endif
    exit(1);
}

typedef struct {
    char  *data;
    size_t len;
    size_t cap;
} sbuf_t;

static void sb_append(sbuf_t *sb, const char *s, size_t n) {
    if (sb->len + n + 1 > sb->cap) {
#ifdef __MAYN__
        sb->cap = sb->cap ? sb->cap * 2 : 256;
#else
        sb->cap = sb->cap ? sb->cap * 2 : 4096;
#endif
        while (sb->len + n + 1 > sb->cap) sb->cap *= 2;
        sb->data = realloc(sb->data, sb->cap);
        if (!sb->data) die("out of memory");
    }
    memcpy(sb->data + sb->len, s, n);
    sb->len += n;
    sb->data[sb->len] = '\0';
}

static void sb_putc(sbuf_t *sb, char c) {
    if (sb->len + 2 <= sb->cap) {
        sb->data[sb->len++] = c;
        sb->data[sb->len] = '\0';
        return;
    }
    sb_append(sb, &c, 1);
}

/* -------------------------------------------------------------------------- */
/* Preprocessor (#include, #define, #ifdef/#ifndef/#else/#endif)              */
/* -------------------------------------------------------------------------- */
#ifdef MAYN_SHRAM_DAEMON
#define MAX_MACROS   128
#define CC_NAME_LEN  24
#define CC_BODY_LEN  64
#define MAX_ARGS     8
#define MAX_LINITS   16
#else
#define MAX_MACROS   512
#define CC_NAME_LEN  48
#define CC_BODY_LEN  256
#define MAX_ARGS     16
#define MAX_LINITS   64
#endif
typedef struct {
    char name[CC_NAME_LEN];
    char body[CC_BODY_LEN];
} macro_t;

static macro_t *pp_macros = NULL;
static int      n_pp_macros = 0;

#ifdef __MAYN_MEX2__
static char mex_abuf[16 * 64];
static char *mex_av[16];
#endif

static macro_t *pp_find(const char *name) {
    char c0 = name[0];
    for (int i = n_pp_macros - 1; i >= 0; i--) {
        if (pp_macros[i].name[0] == c0 && strcmp(pp_macros[i].name, name) == 0) return &pp_macros[i];
    }
    return NULL;
}

static void pp_define(const char *name, const char *body) {
    macro_t *m = pp_find(name);
    if (!m) {
        if (n_pp_macros >= MAX_MACROS) die("too many #define macros");
        m = &pp_macros[n_pp_macros++];
    }
    snprintf(m->name, sizeof(m->name), "%s", name);
    snprintf(m->body, sizeof(m->body), "%s", body);
}

static char *read_file_text(const char *path) {
#ifdef MAYN_SHRAM_DAEMON
    (void)path;
    int len = peek(CC_IPC_BASE + 3);
    char *buf = (char *)malloc(len + 2);
    if (!buf) die("out of memory");
    int i;
    for (i = 0; i < len; i++) buf[i] = peek(CC_SRC_BASE + i);
    buf[len] = 0;
    return buf;
#else
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *buf = malloc((size_t)sz + 1);
    if (!buf) die("out of memory");
    if (sz > 0 && fread(buf, 1, (size_t)sz, f) != (size_t)sz) { free(buf); fclose(f); return NULL; }
    buf[sz] = '\0';
    fclose(f);
    return buf;
#endif
}

static void pp_expand_line(sbuf_t *out, const char *line, int depth) {
    if (depth > 16) { sb_append(out, line, strlen(line)); return; }
    int in_str = 0, in_chr = 0;
    const char *p = line;
    while (*p) {
        if (!in_str && !in_chr && p[0] == '/' && p[1] == '/') break;
        if (!in_chr && *p == '"' && (p == line || p[-1] != '\\')) { in_str = !in_str; sb_putc(out, *p++); continue; }
        if (!in_str && *p == '\'' && (p == line || p[-1] != '\\')) { in_chr = !in_chr; sb_putc(out, *p++); continue; }
        if (!in_str && !in_chr && (isalpha((unsigned char)*p) || *p == '_')) {
            const char *st = p;
            while (isalnum((unsigned char)*p) || *p == '_') p++;
            size_t len = (size_t)(p - st);
            char id[64];
            if (len < sizeof(id)) {
                memcpy(id, st, len); id[len] = '\0';
                macro_t *m = pp_find(id);
                if (m) { pp_expand_line(out, m->body, depth + 1); continue; }
            }
            sb_append(out, st, len);
            continue;
        }
        sb_putc(out, *p++);
    }
    sb_putc(out, '\n');
}

static int pp_eval_or(const char **ps);

static int pp_eval_prim(const char **ps) {
    const char *s = *ps;
    while (*s == ' ' || *s == '\t') s++;
    if (*s == '!') {
        s++;
        *ps = s;
        return !pp_eval_prim(ps);
    }
    if (*s == '(') {
        s++;
        *ps = s;
        int v = pp_eval_or(ps);
        s = *ps;
        while (*s == ' ' || *s == '\t') s++;
        if (*s == ')') s++;
        *ps = s;
        return v;
    }
    if (strncmp(s, "defined", 7) == 0 && !isalnum((unsigned char)s[7]) && s[7] != '_') {
        s += 7;
        while (*s == ' ' || *s == '\t') s++;
        int paren = 0;
        if (*s == '(') { paren = 1; s++; while (*s == ' ' || *s == '\t') s++; }
        char name[64]; int k = 0;
        while ((isalnum((unsigned char)*s) || *s == '_') && k < 63) name[k++] = *s++;
        name[k] = '\0';
        if (paren) { while (*s == ' ' || *s == '\t') s++; if (*s == ')') s++; }
        *ps = s;
        return pp_find(name) != NULL;
    }
    if (isdigit((unsigned char)*s)) {
        char *endp = NULL;
        int64_t v = strtoll(s, &endp, 0);
        *ps = (endp && endp > s) ? endp : (s + 1);
        return v != 0;
    }
    if (isalpha((unsigned char)*s) || *s == '_') {
        char name[64]; int k = 0;
        while ((isalnum((unsigned char)*s) || *s == '_') && k < 63) name[k++] = *s++;
        name[k] = '\0';
        *ps = s;
        macro_t *m = pp_find(name);
        if (!m) return 0;
        if (!m->body[0]) return 1;
        return strtoll(m->body, NULL, 0) != 0;
    }
    *ps = s;
    return 0;
}

static int pp_eval_and(const char **ps) {
    int v = pp_eval_prim(ps);
    for (;;) {
        const char *s = *ps;
        while (*s == ' ' || *s == '\t') s++;
        if (s[0] == '&' && s[1] == '&') {
            s += 2; *ps = s;
            int r = pp_eval_prim(ps);
            v = (v && r) ? 1 : 0;
        } else { *ps = s; break; }
    }
    return v;
}

static int pp_eval_or(const char **ps) {
    int v = pp_eval_and(ps);
    for (;;) {
        const char *s = *ps;
        while (*s == ' ' || *s == '\t') s++;
        if (s[0] == '|' && s[1] == '|') {
            s += 2; *ps = s;
            int r = pp_eval_and(ps);
            v = (v || r) ? 1 : 0;
        } else { *ps = s; break; }
    }
    return v;
}

static void preprocess_file(sbuf_t *out, const char *path, int inc_depth) {
    if (inc_depth > 16) die("#include recursion too deep");
    char *txt = read_file_text(path);
    if (!txt) die("cannot open '%s'", path);

    int cond_stack[32];
    int cond_sp = 0;
    int active = 1;

    char *p = txt;
    while (*p) {
        char *eol = strchr(p, '\n');
        if (eol) *eol = '\0';
        char *s = p;
        while (*s == ' ' || *s == '\t' || *s == '\r') s++;

        if (*s == '#') {
            s++;
            while (*s == ' ' || *s == '\t') s++;
            if (strncmp(s, "ifdef", 5) == 0 && isspace((unsigned char)s[5])) {
                s += 5; while (*s == ' ' || *s == '\t') s++;
                char name[64]; int k = 0;
                while ((isalnum((unsigned char)*s) || *s == '_') && k < 63) name[k++] = *s++;
                name[k] = '\0';
                cond_stack[cond_sp++] = active;
                active = active && (pp_find(name) != NULL);
            } else if (strncmp(s, "ifndef", 6) == 0 && isspace((unsigned char)s[6])) {
                s += 6; while (*s == ' ' || *s == '\t') s++;
                char name[64]; int k = 0;
                while ((isalnum((unsigned char)*s) || *s == '_') && k < 63) name[k++] = *s++;
                name[k] = '\0';
                cond_stack[cond_sp++] = active;
                active = active && (pp_find(name) == NULL);
            } else if (strncmp(s, "if", 2) == 0 && (isspace((unsigned char)s[2]) || s[2] == '(')) {
                s += 2;
                const char *es = s;
                int cond = active ? pp_eval_or(&es) : 0;
                cond_stack[cond_sp++] = active;
                active = active && cond;
            } else if (strncmp(s, "else", 4) == 0 && (s[4] == '\0' || isspace((unsigned char)s[4]))) {
                if (cond_sp > 0) {
                    int parent = cond_stack[cond_sp - 1];
                    active = parent && !active;
                }
            } else if (strncmp(s, "endif", 5) == 0 && (s[5] == '\0' || isspace((unsigned char)s[5]))) {
                if (cond_sp > 0) active = cond_stack[--cond_sp];
            } else if (active && strncmp(s, "define", 6) == 0 && isspace((unsigned char)s[6])) {
                s += 6; while (*s == ' ' || *s == '\t') s++;
                char name[64]; int k = 0;
                while ((isalnum((unsigned char)*s) || *s == '_') && k < 63) name[k++] = *s++;
                name[k] = '\0';
                while (*s == ' ' || *s == '\t') s++;
                /* Trim trailing \r / comment */
                char body[256];
                snprintf(body, sizeof(body), "%s", s);
                char *cm = strstr(body, "//"); if (cm) *cm = '\0';
                char *cm2 = strstr(body, "/*"); if (cm2) *cm2 = '\0';
                size_t bl = strlen(body);
                while (bl > 0 && isspace((unsigned char)body[bl - 1])) body[--bl] = '\0';
                pp_define(name, body);
            } else if (active && strncmp(s, "include", 7) == 0 && isspace((unsigned char)s[7])) {
#ifndef MAYN_SHRAM_DAEMON
                s += 7; while (*s == ' ' || *s == '\t') s++;
                if (*s == '"' || *s == '<') {
                    char endc = (*s == '"') ? '"' : '>';
                    s++;
                    char inc[128]; int k = 0;
                    while (*s && *s != endc && k < 127) inc[k++] = *s++;
                    inc[k] = '\0';
                    char try_path[256];
                    const char *slash = strrchr(path, '/');
                    int found = 0;
                    if (slash) {
                        size_t dlen = (size_t)(slash - path + 1);
                        snprintf(try_path, sizeof(try_path), "%.*s%s", (int)dlen, path, inc);
                        FILE *tf = fopen(try_path, "rb");
                        if (tf) { fclose(tf); preprocess_file(out, try_path, inc_depth + 1); found = 1; }
                    }
                    if (!found) {
                        const char *inc_env = getenv("INCLUDE_DIRS");
                        if (inc_env && inc_env[0]) {
                            const char *ep = inc_env;
                            while (*ep && !found) {
                                const char *col = strchr(ep, ':');
                                size_t dlen = col ? (size_t)(col - ep) : strlen(ep);
                                if (dlen > 0 && dlen < 120) {
                                    snprintf(try_path, sizeof(try_path), "%.*s/%s", (int)dlen, ep, inc);
                                    FILE *tf = fopen(try_path, "rb");
                                    if (tf) { fclose(tf); preprocess_file(out, try_path, inc_depth + 1); found = 1; }
                                }
                                ep = col ? (col + 1) : (ep + dlen);
                            }
                        }
                    }
                    if (!found) {
                        snprintf(try_path, sizeof(try_path), "/include/%s", inc);
                        FILE *tf = fopen(try_path, "rb");
                        if (tf) { fclose(tf); preprocess_file(out, try_path, inc_depth + 1); found = 1; }
                    }
                    if (!found) {
                        snprintf(try_path, sizeof(try_path), "include/%s", inc);
                        FILE *tf = fopen(try_path, "rb");
                        if (tf) { fclose(tf); preprocess_file(out, try_path, inc_depth + 1); found = 1; }
                    }
                    if (!found) {
                        snprintf(try_path, sizeof(try_path), "std/%s", inc);
                        FILE *tf = fopen(try_path, "rb");
                        if (tf) { fclose(tf); preprocess_file(out, try_path, inc_depth + 1); found = 1; }
                    }
                    if (!found) {
                        preprocess_file(out, inc, inc_depth + 1);
                    }
                }
#endif
            }
            sb_putc(out, '\n');
        } else if (active) {
            pp_expand_line(out, p, 0);
        } else {
            sb_putc(out, '\n');
        }

        if (!eol) break;
        p = eol + 1;
    }
    free(txt);
}

/* -------------------------------------------------------------------------- */
/* Lexer                                                                      */
/* -------------------------------------------------------------------------- */
typedef enum {
    TK_EOF = 0,
    TK_IDENT, TK_NUM, TK_STR,
    TK_INT, TK_CHAR, TK_SHORT, TK_LONG, TK_UNSIGNED, TK_SIGNED, TK_CONST, TK_STATIC, TK_EXTERN, TK_INLINE,
    TK_VOID, TK_STRUCT, TK_ENUM, TK_TYPEDEF, TK_SIZEOF,
    TK_IF, TK_ELSE, TK_WHILE, TK_DO, TK_FOR, TK_SWITCH, TK_CASE, TK_DEFAULT,
    TK_RETURN, TK_BREAK, TK_CONTINUE,
    TK_LPAREN, TK_RPAREN, TK_LBRACE, TK_RBRACE, TK_LBRACK, TK_RBRACK,
    TK_SEMI, TK_COMMA, TK_DOT, TK_ELLIPSIS, TK_ARROW, TK_QUESTION, TK_COLON,
    TK_PLUS, TK_MINUS, TK_STAR, TK_SLASH, TK_PERCENT,
    TK_AMP, TK_PIPE, TK_CARET, TK_TILDE, TK_BANG,
    TK_ASSIGN, TK_PLUSEQ, TK_MINUSEQ, TK_STAREQ, TK_SLASHEQ, TK_MODEQ,
    TK_SHLEQ, TK_SHREQ, TK_AMPEQ, TK_PIPEEQ, TK_CARETEQ,
    TK_INC, TK_DEC,
    TK_EQ, TK_NE, TK_LT, TK_LE, TK_GT, TK_GE,
    TK_SHL, TK_SHR, TK_ANDAND, TK_OROR
} tok_kind_t;

typedef struct {
    tok_kind_t kind;
    char       text[128];
    int64_t    num;
    int        line;
} token_t;

static const char *src_buf;
static size_t      src_pos;
static token_t     cur_tok;

static int parse_escape(void) {
    char c = src_buf[src_pos++];
    switch (c) {
        case 'n':  return '\n';
        case 'r':  return '\r';
        case 't':  return '\t';
        case '0':  return '\0';
        case '\\': return '\\';
        case '\'': return '\'';
        case '"':  return '"';
        default:   return (unsigned char)c;
    }
}

static void next_tok(void) {
    for (;;) {
        char c = src_buf[src_pos];
        if (!c) { cur_tok.kind = TK_EOF; cur_tok.line = src_line; cur_tok_line = src_line; return; }
        if (c == '\n') { src_line++; src_pos++; continue; }
        if (isspace((unsigned char)c)) { src_pos++; continue; }
        if (c == '/' && src_buf[src_pos + 1] == '/') {
            src_pos += 2;
            while (src_buf[src_pos] && src_buf[src_pos] != '\n') src_pos++;
            continue;
        }
        if (c == '/' && src_buf[src_pos + 1] == '*') {
            src_pos += 2;
            while (src_buf[src_pos] && !(src_buf[src_pos] == '*' && src_buf[src_pos + 1] == '/')) {
                if (src_buf[src_pos] == '\n') src_line++;
                src_pos++;
            }
            if (src_buf[src_pos]) src_pos += 2;
            continue;
        }
        break;
    }

    cur_tok.line = src_line;
    cur_tok_line = src_line;
    char c = src_buf[src_pos];
    char n = src_buf[src_pos + 1];
    char n2 = n ? src_buf[src_pos + 2] : '\0';

    if (isalpha((unsigned char)c) || c == '_') {
        size_t len = 0;
        while (isalnum((unsigned char)src_buf[src_pos]) || src_buf[src_pos] == '_') {
            if (len < sizeof(cur_tok.text) - 1) cur_tok.text[len++] = src_buf[src_pos];
            src_pos++;
        }
        cur_tok.text[len] = '\0';
        if (strcmp(cur_tok.text, "int") == 0) cur_tok.kind = TK_INT;
        else if (strcmp(cur_tok.text, "char") == 0) cur_tok.kind = TK_CHAR;
        else if (strcmp(cur_tok.text, "short") == 0) cur_tok.kind = TK_SHORT;
        else if (strcmp(cur_tok.text, "long") == 0) cur_tok.kind = TK_LONG;
        else if (strcmp(cur_tok.text, "unsigned") == 0) cur_tok.kind = TK_UNSIGNED;
        else if (strcmp(cur_tok.text, "signed") == 0) cur_tok.kind = TK_SIGNED;
        else if (strcmp(cur_tok.text, "const") == 0) cur_tok.kind = TK_CONST;
        else if (strcmp(cur_tok.text, "static") == 0) cur_tok.kind = TK_STATIC;
        else if (strcmp(cur_tok.text, "extern") == 0) cur_tok.kind = TK_EXTERN;
        else if (strcmp(cur_tok.text, "inline") == 0) cur_tok.kind = TK_INLINE;
        else if (strcmp(cur_tok.text, "void") == 0) cur_tok.kind = TK_VOID;
        else if (strcmp(cur_tok.text, "struct") == 0) cur_tok.kind = TK_STRUCT;
        else if (strcmp(cur_tok.text, "enum") == 0) cur_tok.kind = TK_ENUM;
        else if (strcmp(cur_tok.text, "typedef") == 0) cur_tok.kind = TK_TYPEDEF;
        else if (strcmp(cur_tok.text, "sizeof") == 0) cur_tok.kind = TK_SIZEOF;
        else if (strcmp(cur_tok.text, "if") == 0) cur_tok.kind = TK_IF;
        else if (strcmp(cur_tok.text, "else") == 0) cur_tok.kind = TK_ELSE;
        else if (strcmp(cur_tok.text, "while") == 0) cur_tok.kind = TK_WHILE;
        else if (strcmp(cur_tok.text, "do") == 0) cur_tok.kind = TK_DO;
        else if (strcmp(cur_tok.text, "for") == 0) cur_tok.kind = TK_FOR;
        else if (strcmp(cur_tok.text, "switch") == 0) cur_tok.kind = TK_SWITCH;
        else if (strcmp(cur_tok.text, "case") == 0) cur_tok.kind = TK_CASE;
        else if (strcmp(cur_tok.text, "default") == 0) cur_tok.kind = TK_DEFAULT;
        else if (strcmp(cur_tok.text, "return") == 0) cur_tok.kind = TK_RETURN;
        else if (strcmp(cur_tok.text, "break") == 0) cur_tok.kind = TK_BREAK;
        else if (strcmp(cur_tok.text, "continue") == 0) cur_tok.kind = TK_CONTINUE;
        else cur_tok.kind = TK_IDENT;
        return;
    }

    if (isdigit((unsigned char)c)) {
        char *end = NULL;
        cur_tok.num = (int64_t)strtoll(src_buf + src_pos, &end, 0);
        src_pos = (size_t)(end - src_buf);
        while (src_buf[src_pos] == 'u' || src_buf[src_pos] == 'U' ||
               src_buf[src_pos] == 'l' || src_buf[src_pos] == 'L') src_pos++;
        cur_tok.kind = TK_NUM;
        return;
    }

    if (c == '\'') {
        src_pos++;
        int v = (src_buf[src_pos] == '\\') ? (src_pos++, parse_escape()) : (unsigned char)src_buf[src_pos++];
        if (src_buf[src_pos] != '\'') die("unterminated char literal");
        src_pos++;
        cur_tok.num = v;
        cur_tok.kind = TK_NUM;
        return;
    }

    if (c == '"') {
        src_pos++;
        size_t len = 0;
        while (src_buf[src_pos] && src_buf[src_pos] != '"') {
            int ch = (src_buf[src_pos] == '\\') ? (src_pos++, parse_escape()) : (unsigned char)src_buf[src_pos++];
            if (len < sizeof(cur_tok.text) - 1) cur_tok.text[len++] = (char)ch;
        }
        if (src_buf[src_pos] != '"') die("unterminated string literal");
        src_pos++;
        cur_tok.text[len] = '\0';
        cur_tok.kind = TK_STR;
        return;
    }

    if (c == '<' && n == '<' && n2 == '=') { src_pos += 3; cur_tok.kind = TK_SHLEQ; return; }
    if (c == '>' && n == '>' && n2 == '=') { src_pos += 3; cur_tok.kind = TK_SHREQ; return; }
    if (c == '.' && n == '.' && n2 == '.') { src_pos += 3; cur_tok.kind = TK_ELLIPSIS; return; }

    if (c == '-' && n == '>') { src_pos += 2; cur_tok.kind = TK_ARROW; return; }
    if (c == '=' && n == '=') { src_pos += 2; cur_tok.kind = TK_EQ; return; }
    if (c == '!' && n == '=') { src_pos += 2; cur_tok.kind = TK_NE; return; }
    if (c == '<' && n == '=') { src_pos += 2; cur_tok.kind = TK_LE; return; }
    if (c == '>' && n == '=') { src_pos += 2; cur_tok.kind = TK_GE; return; }
    if (c == '<' && n == '<') { src_pos += 2; cur_tok.kind = TK_SHL; return; }
    if (c == '>' && n == '>') { src_pos += 2; cur_tok.kind = TK_SHR; return; }
    if (c == '&' && n == '&') { src_pos += 2; cur_tok.kind = TK_ANDAND; return; }
    if (c == '|' && n == '|') { src_pos += 2; cur_tok.kind = TK_OROR; return; }
    if (c == '+' && n == '+') { src_pos += 2; cur_tok.kind = TK_INC; return; }
    if (c == '-' && n == '-') { src_pos += 2; cur_tok.kind = TK_DEC; return; }
    if (c == '+' && n == '=') { src_pos += 2; cur_tok.kind = TK_PLUSEQ; return; }
    if (c == '-' && n == '=') { src_pos += 2; cur_tok.kind = TK_MINUSEQ; return; }
    if (c == '*' && n == '=') { src_pos += 2; cur_tok.kind = TK_STAREQ; return; }
    if (c == '/' && n == '=') { src_pos += 2; cur_tok.kind = TK_SLASHEQ; return; }
    if (c == '%' && n == '=') { src_pos += 2; cur_tok.kind = TK_MODEQ; return; }
    if (c == '&' && n == '=') { src_pos += 2; cur_tok.kind = TK_AMPEQ; return; }
    if (c == '|' && n == '=') { src_pos += 2; cur_tok.kind = TK_PIPEEQ; return; }
    if (c == '^' && n == '=') { src_pos += 2; cur_tok.kind = TK_CARETEQ; return; }

    src_pos++;
    switch (c) {
        case '(': cur_tok.kind = TK_LPAREN; break;
        case ')': cur_tok.kind = TK_RPAREN; break;
        case '{': cur_tok.kind = TK_LBRACE; break;
        case '}': cur_tok.kind = TK_RBRACE; break;
        case '[': cur_tok.kind = TK_LBRACK; break;
        case ']': cur_tok.kind = TK_RBRACK; break;
        case ';': cur_tok.kind = TK_SEMI; break;
        case ',': cur_tok.kind = TK_COMMA; break;
        case '.': cur_tok.kind = TK_DOT; break;
        case '?': cur_tok.kind = TK_QUESTION; break;
        case ':': cur_tok.kind = TK_COLON; break;
        case '+': cur_tok.kind = TK_PLUS; break;
        case '-': cur_tok.kind = TK_MINUS; break;
        case '*': cur_tok.kind = TK_STAR; break;
        case '/': cur_tok.kind = TK_SLASH; break;
        case '%': cur_tok.kind = TK_PERCENT; break;
        case '&': cur_tok.kind = TK_AMP; break;
        case '|': cur_tok.kind = TK_PIPE; break;
        case '^': cur_tok.kind = TK_CARET; break;
        case '~': cur_tok.kind = TK_TILDE; break;
        case '!': cur_tok.kind = TK_BANG; break;
        case '=': cur_tok.kind = TK_ASSIGN; break;
        case '<': cur_tok.kind = TK_LT; break;
        case '>': cur_tok.kind = TK_GT; break;
        default: die("unexpected character '%c'", c);
    }
}

static void expect(tok_kind_t k, const char *what) {
    if (cur_tok.kind != k) die("expected %s (got '%s')", what, cur_tok.text);
    next_tok();
}

static int accept(tok_kind_t k) {
    if (cur_tok.kind == k) { next_tok(); return 1; }
    return 0;
}

/* -------------------------------------------------------------------------- */
/* Type, Struct, Enum, Typedef Tables                                         */
/* -------------------------------------------------------------------------- */
typedef int ctype_t; /* Packed 1-word type: (ptr_depth << 12) | ((struct_id + 1) & 0xFFF) */

static ctype_t ct_make(int sid, int ptr) { return (ptr << 12) | ((sid + 1) & 0xFFF); }
static int     ct_sid(ctype_t ct)        { return (ct & 0xFFF) - 1; }
static int     ct_ptr(ctype_t ct)        { return ct >> 12; }
static ctype_t ct_inc(ctype_t ct)        { return ct + 4096; }
static ctype_t ct_dec(ctype_t ct)        { return (ct >= 4096) ? (ct - 4096) : ct; }

typedef struct {
    char    name[CC_NAME_LEN];
    ctype_t type;
    int     offset;
    int     arr_sz; /* 0 if not array */
} field_t;

#ifdef MAYN_SHRAM_DAEMON
#define MAX_STRUCTS  8
#define MAX_FIELDS   8
#define MAX_TYPEDEFS 16
#define MAX_ENUMS    24
#else
#define MAX_STRUCTS  64
#define MAX_FIELDS   32
#define MAX_TYPEDEFS 64
#define MAX_ENUMS    256
#endif

typedef struct {
    char    name[CC_NAME_LEN];
    field_t fields[MAX_FIELDS];
    int     nfields;
    int     size; /* total words */
} struct_def_t;

typedef struct {
    char    name[CC_NAME_LEN];
    ctype_t type;
} typedef_t;

typedef struct {
    char    name[CC_NAME_LEN];
    int64_t val;
} enum_const_t;

static struct_def_t *structs = NULL;
static int           n_structs = 0;
static typedef_t    *typedefs = NULL;
static int           n_typedefs = 0;
static enum_const_t *enum_consts = NULL;
static int           n_enums = 0;

static int find_struct(const char *name) {
    for (int i = 0; i < n_structs; i++) {
        if (strcmp(structs[i].name, name) == 0) return i;
    }
    return -1;
}

static int find_typedef(const char *name) {
    char c0 = name[0];
    for (int i = 0; i < n_typedefs; i++) {
        if (typedefs[i].name[0] == c0 && strcmp(typedefs[i].name, name) == 0) return i;
    }
    return -1;
}

static int find_enum(const char *name, int64_t *val) {
    char c0 = name[0];
    for (int i = n_enums - 1; i >= 0; i--) {
        if (enum_consts[i].name[0] == c0 && strcmp(enum_consts[i].name, name) == 0) { *val = enum_consts[i].val; return 1; }
    }
    return 0;
}

static int type_size(ctype_t t) {
    if (ct_ptr(t) > 0 || ct_sid(t) < 0) return 1;
    return structs[ct_sid(t)].size > 0 ? structs[ct_sid(t)].size : 1;
}

static field_t *find_field(int sid, const char *fname) {
    if (sid < 0 || sid >= n_structs) die("member access on non-struct type");
    struct_def_t *sd = &structs[sid];
    for (int i = 0; i < sd->nfields; i++) {
        if (strcmp(sd->fields[i].name, fname) == 0) return &sd->fields[i];
    }
    die("struct '%s' has no field '%s'", sd->name, fname);
    return NULL;
}

static int is_type_start(void) {
    tok_kind_t k = cur_tok.kind;
    if (k == TK_INT || k == TK_CHAR || k == TK_SHORT || k == TK_LONG ||
        k == TK_UNSIGNED || k == TK_SIGNED || k == TK_CONST || k == TK_STATIC ||
        k == TK_VOID || k == TK_STRUCT || k == TK_ENUM) return 1;
    if (k == TK_IDENT && find_typedef(cur_tok.text) >= 0) return 1;
    return 0;
}

/* -------------------------------------------------------------------------- */
/* Assembly Line Buffer + Peephole Optimizer                                  */
/* -------------------------------------------------------------------------- */
static char **asm_lines = NULL;
static int    n_asm_lines = 0;
static int    cap_asm_lines = 0;

static void emit(const char *fmt, ...) {
    char buf[256];
#ifdef __MAYN__
    int *ap = (int *)&fmt + 1;
    sh_vfmt(buf, sizeof(buf), fmt, ap);
#else
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
#endif
    if (n_asm_lines >= cap_asm_lines) {
        cap_asm_lines = cap_asm_lines ? cap_asm_lines * 2 : 64;
        asm_lines = realloc(asm_lines, (size_t)cap_asm_lines * sizeof(char *));
        if (!asm_lines) die("out of memory");
    }
    asm_lines[n_asm_lines++] = strdup(buf);
}

static void peephole_backtrack(int *pi) {
    int p = *pi - 1;
    while (p >= 0 && !asm_lines[p]) p--;
    *pi = (p >= 0) ? (p - 1) : -1;
}

static void peephole_optimize(void) {
    if (opt_level < 2) return;
    for (int i = 0; i < n_asm_lines; i++) {
        if (!asm_lines[i]) continue;
        const char *a = asm_lines[i];
        if (strcmp(a, "    SP+0 ~> SP") == 0 || strcmp(a, "    #RA ~> RA") == 0) {
            free(asm_lines[i]); asm_lines[i] = NULL;
            peephole_backtrack(&i); continue;
        }
        int j = i + 1;
        while (j < n_asm_lines && !asm_lines[j]) j++;
        if (j >= n_asm_lines) break;
        const char *b = asm_lines[j];

        if (strcmp(a, "    PUSH #RA") == 0 && strcmp(b, "    POP RB") == 0) {
            free(asm_lines[i]); free(asm_lines[j]);
            asm_lines[i] = strdup("    #RA ~> RB"); asm_lines[j] = NULL;
            peephole_backtrack(&i); continue;
        }
        if (strcmp(a, "    PUSH #RA") == 0 && strcmp(b, "    POP RA") == 0) {
            free(asm_lines[i]); free(asm_lines[j]);
            asm_lines[i] = NULL; asm_lines[j] = NULL;
            peephole_backtrack(&i); continue;
        }
        if (strncmp(a, "    JMP _L", 10) == 0) {
            char expected[64];
            snprintf(expected, sizeof(expected), "%s:", a + 8);
            if (strcmp(b, expected) == 0) {
                free(asm_lines[i]); asm_lines[i] = NULL;
                peephole_backtrack(&i); continue;
            }
        }
        if (strncmp(a, "    #RA ~> ", 11) == 0 && strncmp(b, "    #", 5) == 0) {
            char expected[128];
            snprintf(expected, sizeof(expected), "    #%s ~> RA", a + 11);
            if (strcmp(b, expected) == 0) {
                free(asm_lines[j]); asm_lines[j] = NULL;
                peephole_backtrack(&i); continue;
            }
        }
    }
}

/* -------------------------------------------------------------------------- */
/* AST Definitions                                                            */
/* -------------------------------------------------------------------------- */
typedef enum {
    EX_NUM, EX_STR, EX_VAR, EX_CAST, EX_UNARY, EX_POSTINC, EX_BINOP, EX_TERNARY,
    EX_ASSIGN, EX_CALL, EX_INDEX, EX_MEMBER, EX_SIZEOF
} expr_kind_t;

typedef struct expr expr_t;
struct expr {
    expr_kind_t kind;
    tok_kind_t  op;
    int64_t     num;
    char       *name;
    expr_t     *lhs;
    expr_t     *rhs;
    expr_t     *third;   /* ternary else */
    expr_t    **args;
    int         nargs;
};

typedef enum {
    ST_EMPTY, ST_EXPR, ST_DECL, ST_BLOCK, ST_IF, ST_WHILE, ST_DOWHILE,
    ST_FOR, ST_SWITCH, ST_CASE, ST_DEFAULT, ST_RETURN, ST_BREAK, ST_CONTINUE
} stmt_kind_t;

typedef struct stmt stmt_t;
struct stmt {
    stmt_kind_t kind;
    expr_t     *e1;
    expr_t     *e2;
    expr_t     *e3;
    stmt_t     *s1;
    stmt_t     *s2;
    stmt_t     *next;
    char       *name;
    ctype_t     ctype;
    int         arr_sz;
    int64_t     case_val;
    int         case_lbl;
    expr_t    **inits;
    int         n_inits;
};

typedef struct {
    char    name[CC_NAME_LEN];
    char   *params[MAX_ARGS];
    ctype_t ptypes[MAX_ARGS];
    int     nparams;
    int     is_static;
    int     is_variadic;
    int     is_proto;
    stmt_t *body;
} func_t;

#ifdef MAYN_SHRAM_DAEMON
#define MAX_LOCALS  32
#define MAX_GLOBALS 32
#define MAX_FUNCS   32
#define MAX_STRINGS 48
#define MAX_GINITS  16
#else
#define MAX_LOCALS  128
#define MAX_GLOBALS 512
#define MAX_FUNCS   512
#define MAX_STRINGS 1024
#define MAX_GINITS  256
#endif

typedef struct {
    char    name[CC_NAME_LEN];
    ctype_t ctype;
    int     is_array;
    int     is_static;
    int     is_extern;
    int     size;      /* element count */
    int64_t *inits;
    int     n_inits;
} global_t;

typedef struct {
    char  label[24];
    char *data;
} str_lit_t;

#define MAX_LOOPS   32

static global_t  *globals = NULL;
static int        n_globals = 0;
static func_t    *funcs = NULL;
static int        n_funcs = 0;
static str_lit_t *strings = NULL;
static int        n_strings = 0;

static expr_t *new_expr(expr_kind_t k) {
    expr_t *e = calloc(1, sizeof(expr_t));
    if (!e) die("out of memory");
    e->kind = k;
    return e;
}

static stmt_t *new_stmt(stmt_kind_t k) {
    stmt_t *s = calloc(1, sizeof(stmt_t));
    if (!s) die("out of memory");
    s->kind = k;
    return s;
}

static void free_expr(expr_t *e) {
    if (!e) return;
    free_expr(e->lhs);
    free_expr(e->rhs);
    free_expr(e->third);
    for (int i = 0; i < e->nargs; i++) free_expr(e->args[i]);
    if (e->args) free(e->args);
    if (e->name) free(e->name);
    free(e);
}

static void free_stmt(stmt_t *s) {
    while (s) {
        stmt_t *nx = s->next;
        free_expr(s->e1);
        free_expr(s->e2);
        free_expr(s->e3);
        for (int i = 0; i < s->n_inits; i++) free_expr(s->inits[i]);
        if (s->inits) free(s->inits);
        if (s->name) free(s->name);
        free_stmt(s->s1);
        free_stmt(s->s2);
        free(s);
        s = nx;
    }
}

static const char *add_string(const char *s) {
    if (n_strings >= MAX_STRINGS) die("too many string literals");
    str_lit_t *sl = &strings[n_strings++];
    snprintf(sl->label, sizeof(sl->label), "_str_%d", n_strings);
    sl->data = strdup(s);
    return sl->label;
}

/* -------------------------------------------------------------------------- */
/* Type & Enum & Struct Parsing                                               */
/* -------------------------------------------------------------------------- */
static int64_t parse_const_atom(void) {
    int neg = accept(TK_MINUS);
    int64_t v = 0;
    if (cur_tok.kind == TK_NUM) { v = cur_tok.num; next_tok(); }
    else if (cur_tok.kind == TK_IDENT && find_enum(cur_tok.text, &v)) { next_tok(); }
    else die("expected constant integer");
    return neg ? -v : v;
}

static int64_t parse_const_int(void) {
    int64_t v = parse_const_atom();
    while (cur_tok.kind == TK_STAR || cur_tok.kind == TK_PLUS || cur_tok.kind == TK_MINUS) {
        tok_kind_t op = cur_tok.kind;
        next_tok();
        int64_t r = parse_const_atom();
        if (op == TK_STAR) v *= r;
        else if (op == TK_PLUS) v += r;
        else v -= r;
    }
    return v;
}

static ctype_t parse_base_type(void);

static int parse_struct_spec(void) {
    /* 'struct' already consumed */
    char sname[64] = "";
    if (cur_tok.kind == TK_IDENT) {
        snprintf(sname, sizeof(sname), "%s", cur_tok.text);
        next_tok();
    }
    int sid = sname[0] ? find_struct(sname) : -1;
    if (accept(TK_LBRACE)) {
        if (sid < 0) {
            if (n_structs >= MAX_STRUCTS) die("too many structs");
            sid = n_structs++;
            snprintf(structs[sid].name, sizeof(structs[sid].name), "%s", sname[0] ? sname : "_anon");
        }
        struct_def_t *sd = &structs[sid];
        sd->nfields = 0;
        sd->size = 0;
        while (cur_tok.kind != TK_RBRACE && cur_tok.kind != TK_EOF) {
            ctype_t ft = parse_base_type();
            for (;;) {
                ctype_t ftype = ft;
                while (accept(TK_STAR)) ftype = ct_inc(ftype);
                if (cur_tok.kind != TK_IDENT) die("expected struct field name");
                if (sd->nfields >= MAX_FIELDS) die("too many struct fields");
                field_t *f = &sd->fields[sd->nfields++];
                snprintf(f->name, sizeof(f->name), "%s", cur_tok.text);
                f->type = ftype;
                f->offset = sd->size;
                f->arr_sz = 0;
                next_tok();
                if (accept(TK_LBRACK)) {
                    int sz = (int)parse_const_int();
                    expect(TK_RBRACK, "']'");
                    f->arr_sz = sz;
                    sd->size += sz * type_size(ftype);
                } else {
                    sd->size += type_size(ftype);
                }
                if (!accept(TK_COMMA)) break;
            }
            expect(TK_SEMI, "';'");
        }
        expect(TK_RBRACE, "'}'");
        return sid;
    }
    if (sid < 0) {
        if (n_structs >= MAX_STRUCTS) die("too many structs");
        sid = n_structs++;
        snprintf(structs[sid].name, sizeof(structs[sid].name), "%s", sname[0] ? sname : "_anon");
        structs[sid].nfields = 0;
        structs[sid].size = 1;
    }
    return sid;
}

static void parse_enum_spec(void) {
    /* 'enum' already consumed */
    if (cur_tok.kind == TK_IDENT) next_tok();
    if (accept(TK_LBRACE)) {
        int64_t next_val = 0;
        while (cur_tok.kind != TK_RBRACE && cur_tok.kind != TK_EOF) {
            if (cur_tok.kind != TK_IDENT) die("expected enum identifier");
            if (n_enums >= MAX_ENUMS) die("too many enum constants");
            char ename[64];
            snprintf(ename, sizeof(ename), "%s", cur_tok.text);
            next_tok();
            if (accept(TK_ASSIGN)) next_val = parse_const_int();
            snprintf(enum_consts[n_enums].name, sizeof(enum_consts[n_enums].name), "%s", ename);
            enum_consts[n_enums].val = next_val++;
            n_enums++;
            if (!accept(TK_COMMA)) break;
        }
        expect(TK_RBRACE, "'}'");
    }
}

static ctype_t parse_base_type(void) {
    ctype_t ct = ct_make(-1, 0);
    while (accept(TK_CONST) || accept(TK_STATIC) || accept(TK_EXTERN) || accept(TK_INLINE) ||
           accept(TK_UNSIGNED) || accept(TK_SIGNED) || accept(TK_SHORT) || accept(TK_LONG)) {}

    if (accept(TK_STRUCT)) {
        ct = ct_make(parse_struct_spec(), 0);
    } else if (accept(TK_ENUM)) {
        parse_enum_spec();
    } else if (accept(TK_INT) || accept(TK_CHAR) || accept(TK_VOID)) {
        /* scalar */
    } else if (cur_tok.kind == TK_IDENT && find_typedef(cur_tok.text) >= 0) {
        ct = typedefs[find_typedef(cur_tok.text)].type;
        next_tok();
    }
    while (accept(TK_CONST)) {}
    return ct;
}

/* -------------------------------------------------------------------------- */
/* Parser -> AST                                                              */
/* -------------------------------------------------------------------------- */
static expr_t *parse_expr(void);
static expr_t *parse_assign(void);
static expr_t *parse_unary(void);
static stmt_t *parse_stmt(void);
static stmt_t *parse_block(void);

static expr_t *parse_primary(void) {
    if (cur_tok.kind == TK_NUM) {
        expr_t *e = new_expr(EX_NUM);
        e->num = cur_tok.num;
        next_tok();
        return e;
    }
    if (cur_tok.kind == TK_STR) {
        expr_t *e = new_expr(EX_STR);
        e->name = strdup(add_string(cur_tok.text));
        next_tok();
        return e;
    }
    if (accept(TK_SIZEOF)) {
        expect(TK_LPAREN, "'('");
        if (is_type_start()) {
            ctype_t ct = parse_base_type();
            while (accept(TK_STAR)) ct = ct_inc(ct);
            expect(TK_RPAREN, "')'");
            expr_t *e = new_expr(EX_NUM);
            e->num = type_size(ct);
            return e;
        }
        expr_t *sub = parse_expr();
        expect(TK_RPAREN, "')'");
        expr_t *e = new_expr(EX_SIZEOF);
        e->lhs = sub;
        return e;
    }
    if (accept(TK_LPAREN)) {
        /* Handle C-style cast (type)expr */
        if (is_type_start()) {
            ctype_t cast_type = parse_base_type();
            while (accept(TK_STAR)) cast_type = ct_inc(cast_type);
            expect(TK_RPAREN, "')'");
            expr_t *cast = new_expr(EX_CAST);
            cast->num = cast_type;
            cast->lhs = parse_unary();
            return cast;
        }
        expr_t *e = parse_expr();
        expect(TK_RPAREN, "')'");
        return e;
    }
    if (cur_tok.kind == TK_IDENT) {
        int64_t ev = 0;
        if (find_enum(cur_tok.text, &ev)) {
            next_tok();
            expr_t *e = new_expr(EX_NUM);
            e->num = ev;
            return e;
        }
        char name[128];
        snprintf(name, sizeof(name), "%s", cur_tok.text);
        next_tok();
        if (accept(TK_LPAREN)) {
            expr_t *e = new_expr(EX_CALL);
            e->name = strdup(name);
            if (cur_tok.kind != TK_RPAREN) {
                e->args = calloc(MAX_ARGS, sizeof(expr_t *));
                if (!e->args) die("out of memory");
                for (;;) {
                    if (e->nargs >= MAX_ARGS) die("too many call args");
                    e->args[e->nargs++] = parse_assign();
                    if (!accept(TK_COMMA)) break;
                }
            }
            expect(TK_RPAREN, "')'");
            return e;
        }
        expr_t *e = new_expr(EX_VAR);
        e->name = strdup(name);
        return e;
    }
    die("unexpected token in expression");
    return NULL;
}

static expr_t *parse_postfix(void) {
    expr_t *e = parse_primary();
    for (;;) {
        if (accept(TK_LBRACK)) {
            expr_t *idx = parse_expr();
            expect(TK_RBRACK, "']'");
            expr_t *n = new_expr(EX_INDEX);
            n->lhs = e; n->rhs = idx; e = n;
        } else if (cur_tok.kind == TK_DOT || cur_tok.kind == TK_ARROW) {
            tok_kind_t op = cur_tok.kind; next_tok();
            if (cur_tok.kind != TK_IDENT) die("expected field name");
            expr_t *n = new_expr(EX_MEMBER);
            n->op = op; n->lhs = e;
            n->name = strdup(cur_tok.text);
            next_tok();
            e = n;
        } else if (cur_tok.kind == TK_INC || cur_tok.kind == TK_DEC) {
            expr_t *n = new_expr(EX_POSTINC);
            n->op = cur_tok.kind; next_tok();
            n->lhs = e; e = n;
        } else break;
    }
    return e;
}

static expr_t *parse_unary(void) {
    if (cur_tok.kind == TK_MINUS || cur_tok.kind == TK_PLUS  || cur_tok.kind == TK_TILDE ||
        cur_tok.kind == TK_BANG  || cur_tok.kind == TK_STAR  ||
        cur_tok.kind == TK_AMP   || cur_tok.kind == TK_INC   || cur_tok.kind == TK_DEC) {
        tok_kind_t op = cur_tok.kind;
        next_tok();
        expr_t *e = new_expr(EX_UNARY);
        e->op  = op;
        e->lhs = parse_unary();
        return e;
    }
    return parse_postfix();
}

static expr_t *parse_mul(void) {
    expr_t *e = parse_unary();
    while (cur_tok.kind == TK_STAR || cur_tok.kind == TK_SLASH || cur_tok.kind == TK_PERCENT) {
        expr_t *n = new_expr(EX_BINOP);
        n->op = cur_tok.kind; next_tok();
        n->lhs = e; n->rhs = parse_unary(); e = n;
    }
    return e;
}

static expr_t *parse_add(void) {
    expr_t *e = parse_mul();
    while (cur_tok.kind == TK_PLUS || cur_tok.kind == TK_MINUS) {
        expr_t *n = new_expr(EX_BINOP);
        n->op = cur_tok.kind; next_tok();
        n->lhs = e; n->rhs = parse_mul(); e = n;
    }
    return e;
}

static expr_t *parse_shift(void) {
    expr_t *e = parse_add();
    while (cur_tok.kind == TK_SHL || cur_tok.kind == TK_SHR) {
        expr_t *n = new_expr(EX_BINOP);
        n->op = cur_tok.kind; next_tok();
        n->lhs = e; n->rhs = parse_add(); e = n;
    }
    return e;
}

static expr_t *parse_rel(void) {
    expr_t *e = parse_shift();
    while (cur_tok.kind == TK_LT || cur_tok.kind == TK_LE ||
           cur_tok.kind == TK_GT || cur_tok.kind == TK_GE) {
        expr_t *n = new_expr(EX_BINOP);
        n->op = cur_tok.kind; next_tok();
        n->lhs = e; n->rhs = parse_shift(); e = n;
    }
    return e;
}

static expr_t *parse_eq(void) {
    expr_t *e = parse_rel();
    while (cur_tok.kind == TK_EQ || cur_tok.kind == TK_NE) {
        expr_t *n = new_expr(EX_BINOP);
        n->op = cur_tok.kind; next_tok();
        n->lhs = e; n->rhs = parse_rel(); e = n;
    }
    return e;
}

static expr_t *parse_bitand(void) {
    expr_t *e = parse_eq();
    while (accept(TK_AMP)) {
        expr_t *n = new_expr(EX_BINOP); n->op = TK_AMP; n->lhs = e; n->rhs = parse_eq(); e = n;
    }
    return e;
}

static expr_t *parse_bitxor(void) {
    expr_t *e = parse_bitand();
    while (accept(TK_CARET)) {
        expr_t *n = new_expr(EX_BINOP); n->op = TK_CARET; n->lhs = e; n->rhs = parse_bitand(); e = n;
    }
    return e;
}

static expr_t *parse_bitor(void) {
    expr_t *e = parse_bitxor();
    while (accept(TK_PIPE)) {
        expr_t *n = new_expr(EX_BINOP); n->op = TK_PIPE; n->lhs = e; n->rhs = parse_bitxor(); e = n;
    }
    return e;
}

static expr_t *parse_logand(void) {
    expr_t *e = parse_bitor();
    while (accept(TK_ANDAND)) {
        expr_t *n = new_expr(EX_BINOP); n->op = TK_ANDAND; n->lhs = e; n->rhs = parse_bitor(); e = n;
    }
    return e;
}

static expr_t *parse_logor(void) {
    expr_t *e = parse_logand();
    while (accept(TK_OROR)) {
        expr_t *n = new_expr(EX_BINOP); n->op = TK_OROR; n->lhs = e; n->rhs = parse_logand(); e = n;
    }
    return e;
}

static expr_t *parse_ternary(void) {
    expr_t *e = parse_logor();
    if (accept(TK_QUESTION)) {
        expr_t *n = new_expr(EX_TERNARY);
        n->lhs = e;
        n->rhs = parse_expr();
        expect(TK_COLON, "':'");
        n->third = parse_ternary();
        return n;
    }
    return e;
}

static int is_assign_op(tok_kind_t k) {
    return k == TK_ASSIGN || k == TK_PLUSEQ || k == TK_MINUSEQ ||
           k == TK_STAREQ || k == TK_SLASHEQ || k == TK_MODEQ ||
           k == TK_SHLEQ  || k == TK_SHREQ   ||
           k == TK_AMPEQ  || k == TK_PIPEEQ  || k == TK_CARETEQ;
}

static expr_t *parse_assign(void) {
    expr_t *lhs = parse_ternary();
    if (is_assign_op(cur_tok.kind)) {
        expr_t *n = new_expr(EX_ASSIGN);
        n->op = cur_tok.kind; next_tok();
        n->lhs = lhs;
        n->rhs = parse_assign();
        return n;
    }
    return lhs;
}

static expr_t *parse_expr(void) {
    expr_t *e = parse_assign();
    while (accept(TK_COMMA)) {
        expr_t *n = new_expr(EX_BINOP);
        n->op = TK_COMMA;
        n->lhs = e;
        n->rhs = parse_assign();
        e = n;
    }
    return e;
}

static stmt_t *parse_decl_list(ctype_t base) {
    stmt_t *head = NULL, **tail = &head;
    if (accept(TK_SEMI)) return new_stmt(ST_EMPTY); /* e.g. struct Foo { ... }; */
    for (;;) {
        ctype_t ct = base;
        while (accept(TK_STAR)) ct = ct_inc(ct);
        if (cur_tok.kind != TK_IDENT) die("expected variable name");
        stmt_t *d = new_stmt(ST_DECL);
        d->name = strdup(cur_tok.text);
        d->ctype = ct;
        next_tok();
        if (accept(TK_LBRACK)) {
            if (cur_tok.kind == TK_RBRACK) {
                d->arr_sz = -1; /* infer from initializer */
            } else {
                d->arr_sz = (int)parse_const_int();
            }
            expect(TK_RBRACK, "']'");
            if (accept(TK_ASSIGN)) {
                d->inits = calloc(MAX_LINITS, sizeof(expr_t *));
                if (!d->inits) die("out of memory");
                if (cur_tok.kind == TK_STR) {
                    size_t slen = strlen(cur_tok.text);
                    for (size_t k = 0; k <= slen && d->n_inits < MAX_LINITS; k++) {
                        expr_t *ce = new_expr(EX_NUM);
                        ce->num = (unsigned char)cur_tok.text[k];
                        d->inits[d->n_inits++] = ce;
                    }
                    next_tok();
                } else {
                    expect(TK_LBRACE, "'{'");
                    while (cur_tok.kind != TK_RBRACE && cur_tok.kind != TK_EOF) {
                        if (d->n_inits >= MAX_LINITS) die("too many local array initializers");
                        d->inits[d->n_inits++] = parse_assign();
                        if (!accept(TK_COMMA)) break;
                    }
                    expect(TK_RBRACE, "'}'");
                }
            }
            if (d->arr_sz < 0) d->arr_sz = d->n_inits > 0 ? d->n_inits : 1;
        } else if (accept(TK_ASSIGN)) {
            d->e1 = parse_assign();
        }
        *tail = d; tail = &d->next;
        if (!accept(TK_COMMA)) break;
    }
    expect(TK_SEMI, "';'");
    return head;
}

static stmt_t *parse_block(void) {
    expect(TK_LBRACE, "'{'");
    stmt_t *b = new_stmt(ST_BLOCK);
    stmt_t **tail = &b->s1;
    while (cur_tok.kind != TK_RBRACE && cur_tok.kind != TK_EOF) {
        stmt_t *s = is_type_start() ? parse_decl_list(parse_base_type()) : parse_stmt();
        *tail = s;
        while (*tail) tail = &(*tail)->next;
    }
    expect(TK_RBRACE, "'}'");
    return b;
}

static stmt_t *parse_stmt(void) {
    if (cur_tok.kind == TK_LBRACE) return parse_block();
    if (accept(TK_IF)) {
        stmt_t *s = new_stmt(ST_IF);
        expect(TK_LPAREN, "'('"); s->e1 = parse_expr(); expect(TK_RPAREN, "')'");
        s->s1 = parse_stmt();
        if (accept(TK_ELSE)) s->s2 = parse_stmt();
        return s;
    }
    if (accept(TK_WHILE)) {
        stmt_t *s = new_stmt(ST_WHILE);
        expect(TK_LPAREN, "'('"); s->e1 = parse_expr(); expect(TK_RPAREN, "')'");
        s->s1 = parse_stmt();
        return s;
    }
    if (accept(TK_DO)) {
        stmt_t *s = new_stmt(ST_DOWHILE);
        s->s1 = parse_stmt();
        expect(TK_WHILE, "'while'");
        expect(TK_LPAREN, "'('"); s->e1 = parse_expr(); expect(TK_RPAREN, "')'");
        expect(TK_SEMI, "';'");
        return s;
    }
    if (accept(TK_FOR)) {
        stmt_t *s = new_stmt(ST_FOR);
        expect(TK_LPAREN, "'('");
        if (is_type_start()) s->s1 = parse_decl_list(parse_base_type());
        else if (!accept(TK_SEMI)) { s->s1 = new_stmt(ST_EXPR); s->s1->e1 = parse_expr(); expect(TK_SEMI, "';'"); }
        if (cur_tok.kind != TK_SEMI) s->e2 = parse_expr();
        expect(TK_SEMI, "';'");
        if (cur_tok.kind != TK_RPAREN) s->e3 = parse_expr();
        expect(TK_RPAREN, "')'");
        s->s2 = parse_stmt();
        return s;
    }
    if (accept(TK_SWITCH)) {
        stmt_t *s = new_stmt(ST_SWITCH);
        expect(TK_LPAREN, "'('"); s->e1 = parse_expr(); expect(TK_RPAREN, "')'");
        s->s1 = parse_block();
        return s;
    }
    if (accept(TK_CASE)) {
        stmt_t *s = new_stmt(ST_CASE);
        s->case_val = parse_const_int();
        expect(TK_COLON, "':'");
        return s;
    }
    if (accept(TK_DEFAULT)) {
        expect(TK_COLON, "':'");
        return new_stmt(ST_DEFAULT);
    }
    if (accept(TK_BREAK))    { expect(TK_SEMI, "';'"); return new_stmt(ST_BREAK); }
    if (accept(TK_CONTINUE)) { expect(TK_SEMI, "';'"); return new_stmt(ST_CONTINUE); }
    if (accept(TK_RETURN)) {
        stmt_t *s = new_stmt(ST_RETURN);
        if (cur_tok.kind != TK_SEMI) s->e1 = parse_expr();
        expect(TK_SEMI, "';'");
        return s;
    }
    if (accept(TK_SEMI)) return new_stmt(ST_EMPTY);
    stmt_t *s = new_stmt(ST_EXPR);
    s->e1 = parse_expr();
    expect(TK_SEMI, "';'");
    return s;
}

static void parse_top(void) {
    if (accept(TK_TYPEDEF)) {
        ctype_t ct = parse_base_type();
        while (accept(TK_STAR)) ct = ct_inc(ct);
        if (cur_tok.kind != TK_IDENT) die("expected typedef alias name");
        if (n_typedefs >= MAX_TYPEDEFS) die("too many typedefs");
        snprintf(typedefs[n_typedefs].name, sizeof(typedefs[n_typedefs].name), "%s", cur_tok.text);
        typedefs[n_typedefs].type = ct;
        n_typedefs++;
        next_tok();
        expect(TK_SEMI, "';'");
        return;
    }

    int top_static = 0, top_extern = 0;
    while (cur_tok.kind == TK_STATIC || cur_tok.kind == TK_EXTERN || cur_tok.kind == TK_INLINE) {
        if (cur_tok.kind == TK_STATIC) top_static = 1;
        if (cur_tok.kind == TK_EXTERN) top_extern = 1;
        next_tok();
    }

    ctype_t base = parse_base_type();
    if (accept(TK_SEMI)) return; /* standalone struct/enum definition */

    ctype_t ct = base;
    while (accept(TK_STAR)) ct = ct_inc(ct);
    if (cur_tok.kind != TK_IDENT) die("expected top-level identifier");
    char name[64];
    snprintf(name, sizeof(name), "%s", cur_tok.text);
    next_tok();

    if (accept(TK_LPAREN)) {
        func_t *fn = NULL;
        for (int fi = 0; fi < n_funcs; fi++) {
            if (strcmp(funcs[fi].name, name) == 0) { fn = &funcs[fi]; break; }
        }
        int is_new = 0;
        if (!fn) {
            if (n_funcs >= MAX_FUNCS) die("too many functions");
            fn = &funcs[n_funcs];
            memset(fn, 0, sizeof(*fn));
            snprintf(fn->name, sizeof(fn->name), "%s", name);
            is_new = 1;
        }
        fn->nparams = 0;
        fn->is_static = top_static;
        fn->is_variadic = 0;
        if (cur_tok.kind != TK_RPAREN && !(cur_tok.kind == TK_VOID && src_buf[src_pos] == ')')) {
            for (;;) {
                if (accept(TK_ELLIPSIS)) { fn->is_variadic = 1; break; }
                ctype_t pt = parse_base_type();
                while (accept(TK_STAR)) pt = ct_inc(pt);
                if (cur_tok.kind == TK_IDENT) {
                    fn->params[fn->nparams] = strdup(cur_tok.text);
                    next_tok();
                } else {
                    char pbuf[16];
                    snprintf(pbuf, sizeof(pbuf), "_p%d", fn->nparams);
                    fn->params[fn->nparams] = strdup(pbuf);
                }
                fn->ptypes[fn->nparams] = pt;
                fn->nparams++;
                if (!accept(TK_COMMA)) break;
            }
        } else if (cur_tok.kind == TK_VOID) {
            next_tok();
        }
        expect(TK_RPAREN, "')'");
        if (accept(TK_SEMI)) {
            if (is_new) { fn->is_proto = 1; n_funcs++; }
            return;
        }
        fn->is_proto = 0;
        fn->body = parse_block();
        if (is_new) n_funcs++;
    } else {
        for (;;) {
            global_t *g = NULL;
            for (int gi = 0; gi < n_globals; gi++) {
                if (strcmp(globals[gi].name, name) == 0) { g = &globals[gi]; break; }
            }
            if (!g) {
                if (n_globals >= MAX_GLOBALS) die("too many globals");
                g = &globals[n_globals++];
                memset(g, 0, sizeof(*g));
                snprintf(g->name, sizeof(g->name), "%s", name);
                g->is_extern = top_extern;
            } else if (!top_extern) {
                g->is_extern = 0; /* concrete definition overrides prior extern */
            }
            g->is_static = top_static;
            g->ctype = ct;
            g->size = 1;
            if (accept(TK_LBRACK)) {
                g->is_array = 1;
                if (cur_tok.kind == TK_RBRACK) g->size = -1;
                else g->size = (int)parse_const_int();
                expect(TK_RBRACK, "']'");
                if (accept(TK_ASSIGN)) {
                    if (!g->inits) {
                        g->inits = calloc(MAX_GINITS, sizeof(int64_t));
                        if (!g->inits) die("out of memory");
                    }
                    if (cur_tok.kind == TK_STR) {
                        size_t slen = strlen(cur_tok.text);
                        for (size_t k = 0; k <= slen && g->n_inits < MAX_GINITS; k++)
                            g->inits[g->n_inits++] = (unsigned char)cur_tok.text[k];
                        next_tok();
                    } else {
                        expect(TK_LBRACE, "'{'");
                        while (cur_tok.kind != TK_RBRACE && cur_tok.kind != TK_EOF) {
                            if (g->n_inits >= MAX_GINITS) die("too many global initializers");
                            g->inits[g->n_inits++] = parse_const_int();
                            if (!accept(TK_COMMA)) break;
                        }
                        expect(TK_RBRACE, "'}'");
                    }
                }
                if (g->size < 0) g->size = g->n_inits > 0 ? g->n_inits : 1;
            } else if (accept(TK_ASSIGN)) {
                if (!g->inits) {
                    g->inits = calloc(1, sizeof(int64_t));
                    if (!g->inits) die("out of memory");
                }
                g->inits[0] = parse_const_int();
                g->n_inits = 1;
            }
            if (!accept(TK_COMMA)) break;
            ct = base;
            while (accept(TK_STAR)) ct = ct_inc(ct);
            if (cur_tok.kind != TK_IDENT) die("expected global identifier after ','");
            snprintf(name, sizeof(name), "%s", cur_tok.text);
            next_tok();
        }
        expect(TK_SEMI, "';'");
    }
}

/* -------------------------------------------------------------------------- */
/* AST Optimizer                                                              */
/* -------------------------------------------------------------------------- */
static int is_pow2(int64_t v, int *shift) {
    if (v <= 0 || (v & (v - 1)) != 0) return 0;
    int s = 0;
    while ((v >> s) > 1) s++;
    *shift = s;
    return 1;
}

static expr_t *opt_expr(expr_t *e) {
    if (!e || opt_level < 2) return e;
    if (e->lhs)   e->lhs   = opt_expr(e->lhs);
    if (e->rhs)   e->rhs   = opt_expr(e->rhs);
    if (e->third) e->third = opt_expr(e->third);
    for (int i = 0; i < e->nargs; i++) e->args[i] = opt_expr(e->args[i]);

    if (e->kind == EX_TERNARY && e->lhs->kind == EX_NUM) {
        return e->lhs->num ? e->rhs : e->third;
    }

    if (e->kind == EX_UNARY && e->lhs->kind == EX_NUM) {
        int64_t v = e->lhs->num;
        if (e->op == TK_MINUS) { e->kind = EX_NUM; e->num = -v; return e; }
        if (e->op == TK_TILDE) { e->kind = EX_NUM; e->num = ~v; return e; }
        if (e->op == TK_BANG)  { e->kind = EX_NUM; e->num = !v; return e; }
    }

    if (e->kind == EX_BINOP) {
        expr_t *l = e->lhs, *r = e->rhs;
        if (l->kind == EX_NUM && r->kind == EX_NUM) {
            int64_t a = l->num, b = r->num, res = 0;
            int folded = 1;
            switch (e->op) {
                case TK_PLUS:    res = a + b; break;
                case TK_MINUS:   res = a - b; break;
                case TK_STAR:    res = a * b; break;
                case TK_SLASH:   if (b != 0) res = a / b; else folded = 0; break;
                case TK_PERCENT: if (b != 0) res = a % b; else folded = 0; break;
                case TK_SHL:     res = a << b; break;
                case TK_SHR:     res = a >> b; break;
                case TK_AMP:     res = a & b; break;
                case TK_PIPE:    res = a | b; break;
                case TK_CARET:   res = a ^ b; break;
                case TK_EQ:      res = (a == b); break;
                case TK_NE:      res = (a != b); break;
                case TK_LT:      res = (a < b); break;
                case TK_LE:      res = (a <= b); break;
                case TK_GT:      res = (a > b); break;
                case TK_GE:      res = (a >= b); break;
                case TK_ANDAND:  res = (a && b); break;
                case TK_OROR:    res = (a || b); break;
                default: folded = 0; break;
            }
            if (folded) { e->kind = EX_NUM; e->num = res; return e; }
        }
        if (r->kind == EX_NUM) {
            int64_t b = r->num; int sh = 0;
            if ((e->op == TK_PLUS || e->op == TK_MINUS || e->op == TK_PIPE ||
                 e->op == TK_CARET || e->op == TK_SHL || e->op == TK_SHR) && b == 0) return l;
            if ((e->op == TK_STAR || e->op == TK_SLASH) && b == 1) return l;
            if ((e->op == TK_STAR || e->op == TK_AMP) && b == 0) { e->kind = EX_NUM; e->num = 0; return e; }
            if (e->op == TK_STAR && is_pow2(b, &sh)) { e->op = TK_SHL; r->num = sh; return e; }
        }
        if (l->kind == EX_NUM) {
            int64_t a = l->num; int sh = 0;
            if ((e->op == TK_PLUS || e->op == TK_PIPE || e->op == TK_CARET) && a == 0) return r;
            if (e->op == TK_STAR && a == 1) return r;
            if ((e->op == TK_STAR || e->op == TK_AMP) && a == 0) { e->kind = EX_NUM; e->num = 0; return e; }
            if (e->op == TK_STAR && is_pow2(a, &sh)) { e->op = TK_SHL; e->lhs = r; e->rhs = l; l->num = sh; return e; }
        }
    }
    return e;
}

static void opt_stmt(stmt_t *s) {
    if (!s || opt_level < 2) return;
    for (; s; s = s->next) {
        if (s->e1) s->e1 = opt_expr(s->e1);
        if (s->e2) s->e2 = opt_expr(s->e2);
        if (s->e3) s->e3 = opt_expr(s->e3);
        for (int i = 0; i < s->n_inits; i++) s->inits[i] = opt_expr(s->inits[i]);
        if (s->s1) opt_stmt(s->s1);
        if (s->s2) opt_stmt(s->s2);
    }
}

/* -------------------------------------------------------------------------- */
/* Code Generator                                                             */
/* -------------------------------------------------------------------------- */
typedef struct {
    char    name[64];
    ctype_t ctype;
    int     offset;
    int     is_array;
    int     arr_sz;
} local_t;

static local_t *locals = NULL;
static int      n_locals = 0;
static int     local_words;
static int     max_local_words;
static int     lbl_seq = 1;
static int     cur_ret_lbl;
static int     break_stack[MAX_LOOPS];
static int     cont_stack[MAX_LOOPS];
static int     loop_words[MAX_LOOPS];
static int     loop_depth;

static int new_lbl(void) { return lbl_seq++; }

static local_t *find_local(const char *name) {
    char c0 = name[0];
    for (int i = n_locals - 1; i >= 0; i--) {
        if (locals[i].name[0] == c0 && strcmp(locals[i].name, name) == 0) return &locals[i];
    }
    return NULL;
}

static global_t *find_global(const char *name) {
    char c0 = name[0];
    for (int i = 0; i < n_globals; i++) {
        if (globals[i].name[0] == c0 && strcmp(globals[i].name, name) == 0) return &globals[i];
    }
    return NULL;
}

static ctype_t expr_type(const expr_t *e) {
    ctype_t scalar = ct_make(-1, 0);
    if (!e) return scalar;
    if (e->kind == EX_CAST) return (ctype_t)e->num;
    if (e->kind == EX_VAR) {
        local_t *l = find_local(e->name);
        if (l) {
            ctype_t t = l->ctype;
            if (l->is_array) t = ct_inc(t);
            return t;
        }
        global_t *g = find_global(e->name);
        if (g) {
            ctype_t t = g->ctype;
            if (g->is_array) t = ct_inc(t);
            return t;
        }
    }
    if (e->kind == EX_UNARY && e->op == TK_AMP) {
        ctype_t t = expr_type(e->lhs);
        return ct_inc(t);
    }
    if (e->kind == EX_UNARY && e->op == TK_STAR) {
        ctype_t t = expr_type(e->lhs);
        return ct_dec(t);
    }
    if (e->kind == EX_POSTINC || (e->kind == EX_UNARY && (e->op == TK_INC || e->op == TK_DEC)))
        return expr_type(e->lhs);
    if (e->kind == EX_INDEX) {
        ctype_t t = expr_type(e->lhs);
        return ct_dec(t);
    }
    if (e->kind == EX_MEMBER) {
        ctype_t bt = expr_type(e->lhs);
        field_t *f = find_field(ct_sid(bt), e->name);
        ctype_t ft = f->type;
        if (f->arr_sz > 0) ft = ct_inc(ft);
        return ft;
    }
    if (e->kind == EX_BINOP && (e->op == TK_PLUS || e->op == TK_MINUS)) {
        ctype_t left = expr_type(e->lhs), right = expr_type(e->rhs);
        if (ct_ptr(left) && !ct_ptr(right)) return left;
        if (e->op == TK_PLUS && ct_ptr(right) && !ct_ptr(left)) return right;
    }
    return scalar;
}

static int eval_sizeof_expr(const expr_t *e) {
    if (!e) return 1;
    if (e->kind == EX_VAR) {
        local_t *l = find_local(e->name);
        if (l) return (l->is_array ? l->arr_sz : 1) * type_size(l->ctype);
        global_t *g = find_global(e->name);
        if (g) return (g->is_array ? g->size : 1) * type_size(g->ctype);
        return 1;
    }
    if (e->kind == EX_MEMBER) {
        ctype_t bt = expr_type(e->lhs);
        field_t *f = find_field(ct_sid(bt), e->name);
        return (f->arr_sz > 0 ? f->arr_sz : 1) * type_size(f->type);
    }
    return type_size(expr_type(e));
}

static void fmt_fp_slot(char *buf, size_t sz, int off) {
    if (off >= 0) snprintf(buf, sz, "FP+%d", off);
    else          snprintf(buf, sz, "FP-%d", -off);
}

/* Check if an expression is a compile-time-constant array (not a runtime pointer variable) */
static int is_const_array_expr(const expr_t *e) {
    if (e->kind == EX_VAR) {
        local_t *l = find_local(e->name);
        if (l) return l->is_array;
        global_t *g = find_global(e->name);
        if (g) return g->is_array;
    }
    if (e->kind == EX_MEMBER && e->op == TK_DOT) {
        ctype_t bt = expr_type(e->lhs);
        field_t *f = find_field(ct_sid(bt), e->name);
        return f->arr_sz > 0;
    }
    return 0;
}

/* Resolve constant-offset lvalue (local/global var, s.field, arr[const], pts[const].field) */
static int try_const_lval(const expr_t *e, int *is_fp, char *gsym, size_t gsz, int *off_out) {
    if (e->kind == EX_VAR) {
        local_t *l = find_local(e->name);
        if (l) { *is_fp = 1; *off_out = l->offset; return 1; }
        global_t *g = find_global(e->name);
        if (g) { *is_fp = 0; snprintf(gsym, gsz, "_g_%s", g->name); *off_out = 0; return 1; }
        return 0;
    }
    if (e->kind == EX_MEMBER && e->op == TK_DOT) {
        if (!try_const_lval(e->lhs, is_fp, gsym, gsz, off_out)) return 0;
        ctype_t bt = expr_type(e->lhs);
        field_t *f = find_field(ct_sid(bt), e->name);
        *off_out += f->offset;
        return 1;
    }
    if (e->kind == EX_INDEX && e->rhs->kind == EX_NUM && is_const_array_expr(e->lhs)) {
        if (!try_const_lval(e->lhs, is_fp, gsym, gsz, off_out)) return 0;
        int esz = type_size(expr_type(e));
        *off_out += (int)e->rhs->num * esz;
        return 1;
    }
    return 0;
}

static void fmt_const_addr(char *buf, size_t sz, int is_fp, const char *gsym, int off) {
    if (is_fp) {
        fmt_fp_slot(buf, sz, off);
    } else if (off == 0) {
        snprintf(buf, sz, "%s", gsym);
    } else {
        snprintf(buf, sz, "%s+%d", gsym, off);
    }
}

static int is_scalar_value_expr(const expr_t *e) {
    if (e->kind == EX_VAR) {
        local_t *l = find_local(e->name);
        if (l) return !l->is_array && !(ct_sid(l->ctype) >= 0 && ct_ptr(l->ctype) == 0);
        global_t *g = find_global(e->name);
        if (g) return !g->is_array && !(ct_sid(g->ctype) >= 0 && ct_ptr(g->ctype) == 0);
        return 0;
    }
    if (e->kind == EX_MEMBER) {
        ctype_t bt = expr_type(e->lhs);
        field_t *f = find_field(ct_sid(bt), e->name);
        if (f->arr_sz > 0) return 0;
        return !(ct_sid(f->type) >= 0 && ct_ptr(f->type) == 0);
    }
    if (e->kind == EX_INDEX) {
        ctype_t et = expr_type(e);
        return !(ct_sid(et) >= 0 && ct_ptr(et) == 0);
    }
    return 0;
}

static int fmt_simple_src(const expr_t *e, char *buf, size_t sz) {
    if (opt_level < 2) return 0;
    if (e->kind == EX_NUM) { snprintf(buf, sz, "%lld", (long long)e->num); return 1; }
    if (e->kind == EX_STR) { snprintf(buf, sz, "%s", e->name); return 1; }
    int is_fp = 0, off = 0;
    char gsym[96];
    if (try_const_lval(e, &is_fp, gsym, sizeof(gsym), &off)) {
        char addr[112];
        fmt_const_addr(addr, sizeof(addr), is_fp, gsym, off);
        if (is_scalar_value_expr(e)) snprintf(buf, sz, "#%s", addr);
        else                         snprintf(buf, sz, "%s", addr);
        return 1;
    }
    return 0;
}

static int fmt_simple_dst(const expr_t *e, char *buf, size_t sz) {
    if (e->kind == EX_UNARY && e->op == TK_STAR) {
        const expr_t *addr = e->lhs;
        while (addr->kind == EX_CAST) addr = addr->lhs;
        if (addr->kind == EX_NUM) {
            snprintf(buf, sz, "%lld", (long long)addr->num);
            return 1;
        }
    }
    if (opt_level < 2 || !is_scalar_value_expr(e)) return 0;
    int is_fp = 0, off = 0;
    char gsym[96];
    if (try_const_lval(e, &is_fp, gsym, sizeof(gsym), &off)) {
        fmt_const_addr(buf, sz, is_fp, gsym, off);
        return 1;
    }
    return 0;
}

static int compute_max_locals(const stmt_t *s, int cur) {
    int best = cur;
    for (; s; s = s->next) {
        if (s->kind == ST_DECL) {
            int esz = type_size(s->ctype);
            cur += (s->arr_sz > 0) ? (s->arr_sz * esz) : esz;
            if (cur > best) best = cur;
        } else if (s->kind == ST_BLOCK) {
            int b = compute_max_locals(s->s1, cur);
            if (b > best) best = b;
        } else if (s->kind == ST_IF) {
            int b1 = compute_max_locals(s->s1, cur);
            int b2 = compute_max_locals(s->s2, cur);
            if (b1 > best) best = b1;
            if (b2 > best) best = b2;
        } else if (s->kind == ST_WHILE || s->kind == ST_DOWHILE) {
            int b = compute_max_locals(s->s1, cur);
            if (b > best) best = b;
        } else if (s->kind == ST_SWITCH) {
            int b = compute_max_locals(s->s1, cur + 1); /* +1 for switch expr slot */
            if (b > best) best = b;
        } else if (s->kind == ST_FOR) {
            int inner = cur;
            for (const stmt_t *d = s->s1; d; d = d->next) {
                if (d->kind == ST_DECL) {
                    int esz = type_size(d->ctype);
                    inner += (d->arr_sz > 0) ? (d->arr_sz * esz) : esz;
                }
            }
            if (inner > best) best = inner;
            int b = compute_max_locals(s->s2, inner);
            if (b > best) best = b;
        }
    }
    return best;
}

static void gen_expr(const expr_t *e, const char *dst);

static void gen_lval_addr(const expr_t *e) {
    if (opt_level >= 2) {
        int is_fp = 0, off = 0;
        char gsym[96];
        if (try_const_lval(e, &is_fp, gsym, sizeof(gsym), &off)) {
            char addr[112];
            fmt_const_addr(addr, sizeof(addr), is_fp, gsym, off);
            emit("    %s ~> RA", addr);
            return;
        }
    }
    if (e->kind == EX_VAR) {
        local_t *l = find_local(e->name);
        if (l) {
            char slot[32]; fmt_fp_slot(slot, sizeof(slot), l->offset);
            emit("    %s ~> RA", slot);
            return;
        }
        global_t *g = find_global(e->name);
        if (g) { emit("    _g_%s ~> RA", g->name); return; }
        die("undefined '%s'", e->name);
    }
    if (e->kind == EX_UNARY && e->op == TK_STAR) {
        gen_expr(e->lhs, "RA");
        return;
    }
    if (e->kind == EX_MEMBER) {
        ctype_t bt = expr_type(e->lhs);
        field_t *f = find_field(ct_sid(bt), e->name);
        if (e->op == TK_DOT) gen_lval_addr(e->lhs);
        else                 gen_expr(e->lhs, "RA");
        if (f->offset > 0) emit("    RA+%d ~> RA", f->offset);
        return;
    }
    if (e->kind == EX_INDEX) {
        ctype_t et = expr_type(e);
        int esz = type_size(et);
        char s_base[64], s_idx[64];
        if (esz == 1 && fmt_simple_src(e->lhs, s_base, sizeof(s_base)) &&
            fmt_simple_src(e->rhs, s_idx, sizeof(s_idx))) {
            emit("    ADD %s, %s, RA", s_base, s_idx);
            return;
        }
        int sh = 0;
        if (opt_level >= 2 && fmt_simple_src(e->lhs, s_base, sizeof(s_base))) {
            gen_expr(e->rhs, "RA");
            if (esz > 1) {
                if (is_pow2(esz, &sh)) emit("    ALU_OP ALU_SHL, #RA, %d, RA", sh);
                else                   emit("    MUL #RA, %d, RA", esz);
            }
            emit("    ADD %s, #RA, RA", s_base);
            return;
        }
        gen_expr(e->lhs, "RA");
        emit("    PUSH #RA");
        gen_expr(e->rhs, "RA");
        if (esz > 1) {
            if (opt_level >= 2 && is_pow2(esz, &sh)) emit("    ALU_OP ALU_SHL, #RA, %d, RA", sh);
            else                                     emit("    MUL #RA, %d, RA", esz);
        }
        emit("    POP RB");
        emit("    ADD #RB, #RA, RA");
        return;
    }
    die("invalid lvalue");
}

static void emit_alu_binop(tok_kind_t op, const char *sa, const char *sb, const char *dst) {
    switch (op) {
        case TK_PLUS:  emit("    ADD %s, %s, %s", sa, sb, dst); break;
        case TK_MINUS: emit("    SUB %s, %s, %s", sa, sb, dst); break;
        case TK_STAR:  emit("    MUL %s, %s, %s", sa, sb, dst); break;
        case TK_AMP:   emit("    AND %s, %s, %s", sa, sb, dst); break;
        case TK_PIPE:  emit("    OR %s, %s, %s",  sa, sb, dst); break;
        case TK_CARET: emit("    XOR %s, %s, %s", sa, sb, dst); break;
        case TK_SHL:   emit("    ALU_OP ALU_SHL, %s, %s, %s", sa, sb, dst); break;
        case TK_SHR:   emit("    ALU_OP ALU_ASR, %s, %s, %s", sa, sb, dst); break;
        case TK_LT:    emit("    LT %s, %s, %s", sa, sb, dst); break;
        case TK_GT:    emit("    LT %s, %s, %s", sb, sa, dst); break;
        case TK_LE:
            emit("    LT %s, %s, RA", sb, sa);
            emit("    ALU_OP ALU_EQ, #RA, 0, %s", dst);
            break;
        case TK_GE:
            emit("    LT %s, %s, RA", sa, sb);
            emit("    ALU_OP ALU_EQ, #RA, 0, %s", dst);
            break;
        case TK_EQ:
            emit("    ALU_OP ALU_EQ, %s, %s, %s", sa, sb, dst);
            break;
        case TK_NE:
            emit("    ALU_OP ALU_EQ, %s, %s, RA", sa, sb);
            emit("    ALU_OP ALU_EQ, #RA, 0, %s", dst);
            break;
        default: die("unsupported ALU binop");
    }
}

static void emit_signed_pow2_div(const char *sx, int sh, const char *dst) {
    int l_neg = new_lbl(), l_do = new_lbl();
    int64_t bias = ((int64_t)1 << sh) - 1;
    if (strcmp(sx, "#RA") != 0) emit("    %s ~> RA", sx);
    emit("    LT #RA, 0, RC");
    emit("    PUSH #RA");
    emit("    JMP_IF #RC, _L%d", l_neg);
    emit("    POP RA");
    emit("    JMP _L%d", l_do);
    emit("_L%d:", l_neg);
    emit("    POP RA");
    emit("    ADD #RA, %lld, RA", (long long)bias);
    emit("_L%d:", l_do);
    emit("    ALU_OP ALU_ASR, #RA, %d, %s", sh, dst);
}

static void gen_branch_if_false(const expr_t *e, int lbl_false) {
    if (opt_level >= 2 && e->kind == EX_BINOP &&
        (e->op == TK_LT || e->op == TK_GT || e->op == TK_LE || e->op == TK_GE ||
         e->op == TK_EQ || e->op == TK_NE)) {
        char sa[64], sb[64];
        int simple_a = fmt_simple_src(e->lhs, sa, sizeof(sa));
        int simple_b = fmt_simple_src(e->rhs, sb, sizeof(sb));
        const char *op_a = sa, *op_b = sb;

        if (!simple_a && !simple_b) {
            gen_expr(e->lhs, "RA");
            emit("    PUSH #RA");
            gen_expr(e->rhs, "RA");
            emit("    POP RB");
            op_a = "#RB"; op_b = "#RA";
        } else if (!simple_a && simple_b) {
            gen_expr(e->lhs, "RA");
            op_a = "#RA"; op_b = sb;
        } else if (simple_a && !simple_b) {
            gen_expr(e->rhs, "RA");
            op_a = sa; op_b = "#RA";
        }

        int invert = 0;
        switch (e->op) {
            case TK_LT: emit("    LT %s, %s, RC", op_a, op_b); break;
            case TK_GT: emit("    LT %s, %s, RC", op_b, op_a); break;
            case TK_LE: emit("    LT %s, %s, RC", op_b, op_a); invert = 1; break;
            case TK_GE: emit("    LT %s, %s, RC", op_a, op_b); invert = 1; break;
            case TK_EQ: emit("    ALU_OP ALU_EQ, %s, %s, RC", op_a, op_b); break;
            case TK_NE: emit("    ALU_OP ALU_EQ, %s, %s, RC", op_a, op_b); invert = 1; break;
            default: break;
        }
        if (invert) {
            emit("    JMP_IF #RC, _L%d", lbl_false);
        } else {
            int l_ok = new_lbl();
            emit("    _L%d ~> RA", l_ok);
            emit("    _L%d ~> RB", lbl_false);
            emit("    #SW ~> IP");
            emit("_L%d:", l_ok);
        }
        return;
    }

    gen_expr(e, "RC");
    int l_ok = new_lbl();
    emit("    _L%d ~> RA", l_ok);
    emit("    _L%d ~> RB", lbl_false);
    emit("    #SW ~> IP");
    emit("_L%d:", l_ok);
}

static void emit_mexe_sys(int sys_num, const expr_t *e, const char *dst) {
    int i;
    emit("    PUSH %d", sys_num);
    for (i = 0; i < 3; i++) {
        if (i < e->nargs) {
            char s[64];
            if (fmt_simple_src(e->args[i], s, sizeof(s))) emit("    PUSH %s", s);
            else { gen_expr(e->args[i], "RA"); emit("    PUSH #RA"); }
        } else {
            emit("    PUSH 0");
        }
    }
    if (pp_find("__MAYN32__") != NULL) emit("    #0x100011 ~> IP");
    else emit("    #0x1000000000011 ~> IP");
    emit("    SP+4 ~> SP");
    if (strcmp(dst, "RA") != 0 && strcmp(dst, "DROP") != 0) emit("    #RA ~> %s", dst);
}

static void gen_call(const expr_t *e, const char *dst) {
    const char *name = e->name;
    if (mexe_mode) {
        if (strcmp(name, "read") == 0)       { emit_mexe_sys(2, e, dst); return; }
        if (strcmp(name, "write") == 0)      { emit_mexe_sys(3, e, dst); return; }
        if (strcmp(name, "open") == 0)       { emit_mexe_sys(4, e, dst); return; }
        if (strcmp(name, "close") == 0)      { emit_mexe_sys(5, e, dst); return; }
        if (strcmp(name, "unlink") == 0)     { emit_mexe_sys(6, e, dst); return; }
        if (strcmp(name, "mkdir") == 0)      { emit_mexe_sys(7, e, dst); return; }
        if (strcmp(name, "chdir") == 0)      { emit_mexe_sys(8, e, dst); return; }
        if (strcmp(name, "putchar") == 0 || strcmp(name, "putc") == 0) { emit_mexe_sys(13, e, dst); return; }
        if (strcmp(name, "putint") == 0)     { emit_mexe_sys(11, e, dst); return; }
        if (strcmp(name, "puts") == 0)       { emit_mexe_sys(12, e, dst); return; }
        if (strcmp(name, "getchar") == 0 || strcmp(name, "getc") == 0) { emit_mexe_sys(14, e, dst); return; }
        if (strcmp(name, "getpid") == 0)     { emit_mexe_sys(9, e, dst); return; }
        if (strcmp(name, "ticks") == 0)      { emit_mexe_sys(10, e, dst); return; }
        if (strcmp(name, "sync") == 0)       { emit_mexe_sys(15, e, dst); return; }
        if (strcmp(name, "bank_alloc") == 0) { emit_mexe_sys(16, e, dst); return; }
        if (strcmp(name, "bank_free") == 0)  { emit_mexe_sys(17, e, dst); return; }
        if (strcmp(name, "bank_map") == 0)   { emit_mexe_sys(18, e, dst); return; }
        if (strcmp(name, "sdiv") == 0)       { emit_mexe_sys(19, e, dst); return; }
        if (strcmp(name, "smod") == 0)       { emit_mexe_sys(20, e, dst); return; }
        if (strcmp(name, "stat") == 0 || strcmp(name, "sys_stat") == 0) { emit_mexe_sys(21, e, dst); return; }
        if (strcmp(name, "readdir_at") == 0 || strcmp(name, "sys_readdir") == 0) { emit_mexe_sys(22, e, dst); return; }
        if (strcmp(name, "getcwd") == 0)     { emit_mexe_sys(23, e, dst); return; }
        if (strcmp(name, "sys_argc") == 0)   { emit_mexe_sys(24, e, dst); return; }
        if (strcmp(name, "sys_argv") == 0)   { emit_mexe_sys(25, e, dst); return; }
        if (strcmp(name, "hwinfo") == 0)     { emit_mexe_sys(29, e, dst); return; }
        if (strcmp(name, "rename") == 0)     { emit_mexe_sys(30, e, dst); return; }
        if (strcmp(name, "gfx_sys") == 0)    { emit_mexe_sys(32, e, dst); return; }
        if (strcmp(name, "lseek") == 0)      { emit_mexe_sys(33, e, dst); return; }
        if (strcmp(name, "res_req") == 0)    { emit_mexe_sys(34, e, dst); return; }
        if (strcmp(name, "res_rel") == 0)    { emit_mexe_sys(35, e, dst); return; }
        if (strcmp(name, "dup") == 0)        { emit_mexe_sys(36, e, dst); return; }
        if (strcmp(name, "dup2") == 0)       { emit_mexe_sys(37, e, dst); return; }
        if (strcmp(name, "pipe") == 0)       { emit_mexe_sys(38, e, dst); return; }
        if (strcmp(name, "wm_sys") == 0)     { emit_mexe_sys(39, e, dst); return; }
        if (strcmp(name, "system") == 0 || strcmp(name, "sh_exec") == 0) { emit_mexe_sys(40, e, dst); return; }
        if (strcmp(name, "getenv") == 0)     { emit_mexe_sys(41, e, dst); return; }
        if (strcmp(name, "setenv") == 0)     { emit_mexe_sys(42, e, dst); return; }
        if (strcmp(name, "unsetenv") == 0)   { emit_mexe_sys(43, e, dst); return; }
        if (strcmp(name, "env_at") == 0)     { emit_mexe_sys(44, e, dst); return; }
    }
    if (strcmp(name, "putc") == 0) {
        char s[64];
        if (fmt_simple_src(e->args[0], s, sizeof(s))) emit("    %s ~> UART_TX", s);
        else gen_expr(e->args[0], "UART_TX");
        return;
    }
    if (strcmp(name, "getc") == 0) { emit("    #UART_RX ~> %s", dst); return; }
    if (strcmp(name, "cycles") == 0) { emit("    #TIMER_CYCLES ~> %s", dst); return; }
    if (strcmp(name, "halt") == 0) { emit("    HALT"); return; }
    if (strcmp(name, "peek") == 0) {
        if (e->args[0]->kind == EX_NUM && strcmp(dst, "DROP") != 0) {
            expr_t deref;
            memset(&deref, 0, sizeof(deref));
            deref.kind = EX_UNARY;
            deref.op = TK_STAR;
            deref.lhs = e->args[0];
            gen_expr(&deref, dst);
            return;
        }
        gen_expr(e->args[0], "RA");
        emit("    #RA+0 ~> %s", dst);
        return;
    }
    if (strcmp(name, "poke") == 0) {
        char sv[64];
        if (e->args[0]->kind == EX_NUM) {
            char addr[64];
            expr_t deref;
            memset(&deref, 0, sizeof(deref));
            deref.kind = EX_UNARY;
            deref.op = TK_STAR;
            deref.lhs = e->args[0];
            if (!fmt_simple_dst(&deref, addr, sizeof(addr))) die("constant pointer address");
            gen_expr(e->args[1], addr);
            return;
        }
        if (fmt_simple_src(e->args[1], sv, sizeof(sv))) {
            gen_expr(e->args[0], "RB");
            emit("    %s ~> RB+0", sv);
        } else {
            gen_expr(e->args[0], "RA");
            emit("    PUSH #RA");
            gen_expr(e->args[1], "RA");
            emit("    POP RB");
            emit("    #RA ~> RB+0");
        }
        return;
    }
    if (strcmp(name, "mux_map") == 0) {
        gen_expr(e->args[0], "MUX_IDX");
        gen_expr(e->args[1], "MUX_TILE");
        gen_expr(e->args[2], "MUX_OFFSET");
        emit("    1 ~> MUX_CTRL");
        return;
    }
    if (strcmp(name, "call_addr") == 0) {
        gen_expr(e->args[0], "RA");
        emit("    #RA ~> IP");
        if (strcmp(dst, "RA") != 0 && strcmp(dst, "DROP") != 0) emit("    #RA ~> %s", dst);
        return;
    }
    if (strcmp(name, "asm") == 0) {
        if (e->nargs != 1 || e->args[0]->kind != EX_STR) die("asm() requires a string literal");
        for (int i = 0; i < n_strings; i++) {
            if (strcmp(strings[i].label, e->args[0]->name) == 0) {
                emit("%s", strings[i].data);
                return;
            }
        }
        die("asm() string literal not found");
    }
    if (strcmp(name, "fn_addr") == 0) {
        if (e->nargs != 1 || e->args[0]->kind != EX_VAR) die("fn_addr() requires a function name");
        if (strcmp(dst, "DROP") != 0) emit("    fn_%s ~> %s", e->args[0]->name, dst);
        return;
    }

    int callee_var = 0;
    for (int fi = 0; fi < n_funcs; fi++) {
        if (strcmp(funcs[fi].name, name) == 0) { callee_var = funcs[fi].is_variadic; break; }
    }
    if (callee_var) {
        for (int i = e->nargs - 1; i >= 0; i--) {
            char s[64];
            if (fmt_simple_src(e->args[i], s, sizeof(s))) emit("    PUSH %s", s);
            else { gen_expr(e->args[i], "RA"); emit("    PUSH #RA"); }
        }
    } else {
        for (int i = 0; i < e->nargs; i++) {
            char s[64];
            if (fmt_simple_src(e->args[i], s, sizeof(s))) emit("    PUSH %s", s);
            else { gen_expr(e->args[i], "RA"); emit("    PUSH #RA"); }
        }
    }
    emit("    CALL fn_%s", name);
    if (e->nargs > 0) emit("    SP+%d ~> SP", e->nargs);
    if (strcmp(dst, "RA") != 0 && strcmp(dst, "DROP") != 0) emit("    #RA ~> %s", dst);
}

static void gen_expr_impl(const expr_t *e, const char *dst, char *scratch) {
    char *s = scratch, *sa = scratch + 64, *sb = scratch + 128, *sd = scratch + 192;

    if (e->kind == EX_CAST) { gen_expr(e->lhs, dst); return; }
    if (e->kind == EX_NUM) {
        if (strcmp(dst, "DROP") != 0) emit("    %lld ~> %s", (long long)e->num, dst);
        return;
    }
    if (e->kind == EX_SIZEOF) {
        int sz = eval_sizeof_expr(e->lhs);
        if (strcmp(dst, "DROP") != 0) emit("    %d ~> %s", sz, dst);
        return;
    }
    if (e->kind == EX_STR) {
        if (strcmp(dst, "DROP") != 0) emit("    %s ~> %s", e->name, dst);
        return;
    }
    if (e->kind == EX_VAR) {
        if (strcmp(dst, "DROP") == 0) return;
        local_t *l = find_local(e->name);
        if (l) {
            fmt_fp_slot(s, 64, l->offset);
            if (l->is_array || (ct_sid(l->ctype) >= 0 && ct_ptr(l->ctype) == 0))
                emit("    %s ~> %s", s, dst);
            else
                emit("    #%s ~> %s", s, dst);
            return;
        }
        global_t *g = find_global(e->name);
        if (g) {
            if (g->is_array || (ct_sid(g->ctype) >= 0 && ct_ptr(g->ctype) == 0))
                emit("    _g_%s ~> %s", g->name, dst);
            else
                emit("    #_g_%s ~> %s", g->name, dst);
            return;
        }
        die("undefined variable '%s'", e->name);
    }
    if (e->kind == EX_CALL) { gen_call(e, dst); return; }
    if (e->kind == EX_INDEX || e->kind == EX_MEMBER) {
        if (opt_level >= 2 && strcmp(dst, "DROP") != 0 && fmt_simple_src(e, s, 64)) {
            emit("    %s ~> %s", s, dst);
            return;
        }
        gen_lval_addr(e);
        if (strcmp(dst, "DROP") != 0) {
            ctype_t t = expr_type(e);
            if (e->kind == EX_MEMBER) {
                ctype_t bt = expr_type(e->lhs);
                field_t *f = find_field(ct_sid(bt), e->name);
                if (f->arr_sz > 0) {
                    if (strcmp(dst, "RA") != 0) emit("    #RA ~> %s", dst);
                    return;
                }
            }
            if (ct_sid(t) >= 0 && ct_ptr(t) == 0) {
                if (strcmp(dst, "RA") != 0) emit("    #RA ~> %s", dst);
            } else {
                emit("    #RA+0 ~> %s", dst);
            }
        }
        return;
    }
    if (e->kind == EX_TERNARY) {
        int l_else = new_lbl(), l_end = new_lbl();
        gen_branch_if_false(e->lhs, l_else);
        gen_expr(e->rhs, dst);
        emit("    JMP _L%d", l_end);
        emit("_L%d:", l_else);
        gen_expr(e->third, dst);
        emit("_L%d:", l_end);
        return;
    }
    if (e->kind == EX_POSTINC) {
        ctype_t pt = expr_type(e->lhs);
        int step = ct_ptr(pt) ? type_size(ct_dec(pt)) : 1;
        int delta = (e->op == TK_INC) ? step : -step;
        if (fmt_simple_dst(e->lhs, sd, 64)) {
            if (strcmp(dst, "DROP") == 0) {
                emit("    #%s ~> RA", sd);
                if (delta > 0) emit("    RA+%d ~> %s", step, sd);
                else           emit("    RA-%d ~> %s", step, sd);
                return;
            }
            emit("    #%s ~> RB", sd);
            emit("    #RB ~> RA");
            if (delta > 0) emit("    RA+%d ~> %s", step, sd);
            else           emit("    RA-%d ~> %s", step, sd);
            emit("    #RB ~> %s", dst);
            return;
        }
        gen_lval_addr(e->lhs);
        emit("    #RA+0 ~> RB");
        emit("    ADD #RB, %d, RC", delta);
        emit("    #RC ~> RA+0");
        if (strcmp(dst, "DROP") != 0) emit("    #RB ~> %s", dst);
        return;
    }
    if (e->kind == EX_UNARY) {
        if (e->op == TK_STAR) {
            const expr_t *addr = e->lhs;
            while (addr->kind == EX_CAST) addr = addr->lhs;
            if (addr->kind == EX_NUM && strcmp(dst, "DROP") != 0) {
                emit("    #%lld ~> %s", (long long)addr->num, dst);
                return;
            }
            gen_expr(e->lhs, "RA");
            if (strcmp(dst, "DROP") != 0) emit("    #RA+0 ~> %s", dst);
            return;
        }
        if (e->op == TK_AMP) {
            if (e->lhs->kind == EX_VAR && !find_local(e->lhs->name) && !find_global(e->lhs->name)) {
                if (strcmp(dst, "DROP") != 0) emit("    fn_%s ~> %s", e->lhs->name, dst);
                return;
            }
            gen_lval_addr(e->lhs);
            if (strcmp(dst, "RA") != 0 && strcmp(dst, "DROP") != 0) emit("    #RA ~> %s", dst);
            return;
        }
        if (e->op == TK_INC || e->op == TK_DEC) {
            ctype_t pt = expr_type(e->lhs);
            int step = ct_ptr(pt) ? type_size(ct_dec(pt)) : 1;
            int delta = (e->op == TK_INC) ? step : -step;
            if (fmt_simple_dst(e->lhs, sd, 64)) {
                emit("    #%s ~> RA", sd);
                if (delta > 0) emit("    RA+%d ~> %s", step, sd);
                else           emit("    RA-%d ~> %s", step, sd);
                if (strcmp(dst, sd) != 0 && strcmp(dst, "DROP") != 0) emit("    #%s ~> %s", sd, dst);
                return;
            }
            gen_lval_addr(e->lhs);
            emit("    #RA+0 ~> RB");
            emit("    ADD #RB, %d, RB", delta);
            emit("    #RB ~> RA+0");
            if (strcmp(dst, "DROP") != 0) emit("    #RB ~> %s", dst);
            return;
        }
        const char *op_a = "#RA";
        if (fmt_simple_src(e->lhs, sa, 64)) op_a = sa;
        else gen_expr(e->lhs, "RA");
        if (e->op == TK_MINUS)      emit("    SUB 0, %s, %s", op_a, dst);
        else if (e->op == TK_PLUS)  { if (strcmp(dst, "DROP") != 0) emit("    %s ~> %s", op_a, dst); }
        else if (e->op == TK_TILDE) emit("    XOR %s, -1, %s", op_a, dst);
        else if (e->op == TK_BANG)  emit("    ALU_OP ALU_EQ, %s, 0, %s", op_a, dst);
        return;
    }
    if (e->kind == EX_ASSIGN) {
        ctype_t assign_type = expr_type(e->lhs);
        int ptr_step = ct_ptr(assign_type) && (e->op == TK_PLUSEQ || e->op == TK_MINUSEQ)
                     ? type_size(ct_dec(assign_type)) : 1;
        if (ptr_step == 1 && fmt_simple_dst(e->lhs, sd, 64)) {
            if (e->op == TK_ASSIGN) {
                gen_expr(e->rhs, sd);
                if (strcmp(dst, sd) != 0 && strcmp(dst, "DROP") != 0) emit("    #%s ~> %s", sd, dst);
                return;
            }
            if (e->rhs->kind == EX_NUM && e->rhs->num == 1 && (e->op == TK_PLUSEQ || e->op == TK_MINUSEQ)) {
                emit("    #%s ~> RA", sd);
                if (e->op == TK_PLUSEQ) emit("    RA+1 ~> %s", sd);
                else                    emit("    RA-1 ~> %s", sd);
                if (strcmp(dst, "DROP") != 0) emit("    #%s ~> %s", sd, dst);
                return;
            }
            if (e->op == TK_SLASHEQ || e->op == TK_MODEQ) {
                int sh = 0;
                if (opt_level >= 2 && e->op == TK_SLASHEQ && e->rhs->kind == EX_NUM && is_pow2(e->rhs->num, &sh)) {
                    char cur_src[64];
                    snprintf(cur_src, sizeof(cur_src), "#%s", sd);
                    emit_signed_pow2_div(cur_src, sh, sd);
                    if (strcmp(dst, sd) != 0 && strcmp(dst, "DROP") != 0) emit("    #%s ~> %s", sd, dst);
                    return;
                }
                emit("    PUSH #%s", sd);
                gen_expr(e->rhs, "RA");
                emit("    PUSH #RA");
                emit("    CALL %s", (e->op == TK_SLASHEQ) ? "__rt_sdiv" : "__rt_smod");
                mexe_used_div = 1;
                emit("    SP+2 ~> SP");
                emit("    #RA ~> %s", sd);
                if (strcmp(dst, "RA") != 0 && strcmp(dst, "DROP") != 0) emit("    #RA ~> %s", dst);
                return;
            }
            tok_kind_t bop = (e->op == TK_PLUSEQ) ? TK_PLUS : (e->op == TK_MINUSEQ) ? TK_MINUS :
                             (e->op == TK_STAREQ) ? TK_STAR : (e->op == TK_SHLEQ) ? TK_SHL :
                             (e->op == TK_SHREQ)  ? TK_SHR  : (e->op == TK_AMPEQ) ? TK_AMP :
                             (e->op == TK_PIPEEQ) ? TK_PIPE : TK_CARET;
            char cur_src[64];
            snprintf(cur_src, sizeof(cur_src), "#%s", sd);
            if (fmt_simple_src(e->rhs, sb, 64)) emit_alu_binop(bop, cur_src, sb, sd);
            else { gen_expr(e->rhs, "RA"); emit_alu_binop(bop, cur_src, "#RA", sd); }
            if (strcmp(dst, "DROP") != 0) emit("    #%s ~> %s", sd, dst);
            return;
        }

        gen_lval_addr(e->lhs);
        emit("    PUSH #RA");
        gen_expr(e->rhs, "RA");
        if (ptr_step > 1) emit("    MUL #RA, %d, RA", ptr_step);
        emit("    POP RB");
        if (e->op != TK_ASSIGN) {
            if (e->op == TK_SLASHEQ || e->op == TK_MODEQ) {
                emit("    PUSH #RB");
                emit("    PUSH #RB+0");
                emit("    PUSH #RA");
                emit("    CALL %s", (e->op == TK_SLASHEQ) ? "__rt_sdiv" : "__rt_smod");
                mexe_used_div = 1;
                emit("    SP+2 ~> SP");
                emit("    POP RB");
            } else {
                emit("    #RB+0 ~> RC");
                if (e->op == TK_PLUSEQ)  emit("    ADD #RC, #RA, RA");
                if (e->op == TK_MINUSEQ) emit("    SUB #RC, #RA, RA");
                if (e->op == TK_STAREQ)  emit("    MUL #RC, #RA, RA");
                if (e->op == TK_SHLEQ)   emit("    ALU_OP ALU_SHL, #RC, #RA, RA");
                if (e->op == TK_SHREQ)   emit("    ALU_OP ALU_ASR, #RC, #RA, RA");
                if (e->op == TK_AMPEQ)   emit("    AND #RC, #RA, RA");
                if (e->op == TK_PIPEEQ)  emit("    OR  #RC, #RA, RA");
                if (e->op == TK_CARETEQ) emit("    XOR #RC, #RA, RA");
            }
        }
        emit("    #RA ~> RB+0");
        if (strcmp(dst, "RA") != 0 && strcmp(dst, "DROP") != 0) emit("    #RA ~> %s", dst);
        return;
    }
    if (e->kind == EX_BINOP) {
        if (e->op == TK_PLUS || e->op == TK_MINUS) {
            ctype_t lt = expr_type(e->lhs), rt = expr_type(e->rhs);
            int lp = ct_ptr(lt), rp = ct_ptr(rt);
            if (e->op == TK_MINUS && lp && rp) {
                int step = type_size(ct_dec(lt));
                if (step > 1) {
                    gen_expr(e->lhs, "RA");
                    emit("    PUSH #RA");
                    gen_expr(e->rhs, "RA");
                    emit("    POP RB");
                    emit("    SUB #RB, #RA, RA");
                    emit("    PUSH #RA");
                    emit("    PUSH %d", step);
                    emit("    CALL __rt_sdiv");
                    mexe_used_div = 1;
                    emit("    SP+2 ~> SP");
                    if (strcmp(dst, "RA") != 0 && strcmp(dst, "DROP") != 0) emit("    #RA ~> %s", dst);
                    return;
                }
            }
            if ((lp && !rp) || (e->op == TK_PLUS && rp && !lp)) {
                int step = type_size(ct_dec(lp ? lt : rt));
                if (step > 1) {
                    gen_expr(e->lhs, "RA");
                    emit("    PUSH #RA");
                    gen_expr(e->rhs, "RA");
                    if (lp) emit("    MUL #RA, %d, RA", step);
                    emit("    POP RB");
                    if (!lp) emit("    MUL #RB, %d, RB", step);
                    emit("    %s #RB, #RA, %s", e->op == TK_MINUS ? "SUB" : "ADD", dst);
                    return;
                }
            }
        }
        if (e->op == TK_COMMA) {
            gen_expr(e->lhs, "DROP");
            gen_expr(e->rhs, dst);
            return;
        }
        if (e->op == TK_ANDAND) {
            int l_false = new_lbl(), l_end = new_lbl();
            gen_branch_if_false(e->lhs, l_false);
            gen_branch_if_false(e->rhs, l_false);
            emit("    1 ~> %s", dst);
            emit("    JMP _L%d", l_end);
            emit("_L%d:", l_false);
            emit("    0 ~> %s", dst);
            emit("_L%d:", l_end);
            return;
        }
        if (e->op == TK_OROR) {
            int l_true = new_lbl(), l_end = new_lbl();
            gen_expr(e->lhs, "RA");
            emit("    JMP_IF #RA, _L%d", l_true);
            gen_expr(e->rhs, "RA");
            emit("    JMP_IF #RA, _L%d", l_true);
            emit("    0 ~> %s", dst);
            emit("    JMP _L%d", l_end);
            emit("_L%d:", l_true);
            emit("    1 ~> %s", dst);
            emit("_L%d:", l_end);
            return;
        }
        if (e->op == TK_SLASH || e->op == TK_PERCENT) {
            int sh = 0;
            if (opt_level >= 2 && e->op == TK_SLASH && e->rhs->kind == EX_NUM && is_pow2(e->rhs->num, &sh)) {
                if (fmt_simple_src(e->lhs, sa, 64)) emit_signed_pow2_div(sa, sh, dst);
                else { gen_expr(e->lhs, "RA"); emit_signed_pow2_div("#RA", sh, dst); }
                return;
            }
            if (fmt_simple_src(e->lhs, sa, 64) && fmt_simple_src(e->rhs, sb, 64)) {
                emit("    PUSH %s", sa);
                emit("    PUSH %s", sb);
            } else {
                gen_expr(e->lhs, "RA");
                emit("    PUSH #RA");
                gen_expr(e->rhs, "RA");
                emit("    PUSH #RA");
            }
            emit("    CALL %s", (e->op == TK_SLASH) ? "__rt_sdiv" : "__rt_smod");
            mexe_used_div = 1;
            emit("    SP+2 ~> SP");
            if (strcmp(dst, "RA") != 0 && strcmp(dst, "DROP") != 0) emit("    #RA ~> %s", dst);
            return;
        }

        int simple_a = fmt_simple_src(e->lhs, sa, 64);
        int simple_b = fmt_simple_src(e->rhs, sb, 64);
        if (simple_a && simple_b) { emit_alu_binop(e->op, sa, sb, dst); return; }
        if (!simple_a && simple_b) {
            if (opt_level >= 2 && (e->op == TK_PLUS || e->op == TK_MINUS || e->op == TK_STAR ||
                                   e->op == TK_AMP  || e->op == TK_PIPE  || e->op == TK_CARET ||
                                   e->op == TK_SHL  || e->op == TK_SHR   || e->op == TK_LT ||
                                   e->op == TK_GE   || e->op == TK_EQ    || e->op == TK_NE)) {
                gen_expr(e->lhs, "ALU_A");
                emit("    %s ~> ALU_B", sb);
                if (e->op == TK_PLUS)       emit("    #ALU_ADD ~> %s", dst);
                else if (e->op == TK_MINUS) emit("    #ALU_SUB ~> %s", dst);
                else if (e->op == TK_STAR)  emit("    #ALU_MUL ~> %s", dst);
                else if (e->op == TK_AMP)   emit("    #ALU_AND ~> %s", dst);
                else if (e->op == TK_PIPE)  emit("    #ALU_OR ~> %s", dst);
                else if (e->op == TK_CARET) emit("    #ALU_XOR ~> %s", dst);
                else if (e->op == TK_SHL)   emit("    #ALU_SHL ~> %s", dst);
                else if (e->op == TK_SHR)   emit("    #ALU_ASR ~> %s", dst);
                else if (e->op == TK_LT)    emit("    #ALU_LT ~> %s", dst);
                else if (e->op == TK_EQ)    emit("    #ALU_EQ ~> %s", dst);
                else if (e->op == TK_GE)  { emit("    #ALU_LT ~> RA"); emit("    ALU_OP ALU_EQ, #RA, 0, %s", dst); }
                else if (e->op == TK_NE)  { emit("    #ALU_EQ ~> RA"); emit("    ALU_OP ALU_EQ, #RA, 0, %s", dst); }
                return;
            }
            gen_expr(e->lhs, "RA");
            emit_alu_binop(e->op, "#RA", sb, dst);
            return;
        }
        if (simple_a && !simple_b) {
            if (opt_level >= 2 && (e->op == TK_PLUS || e->op == TK_MINUS || e->op == TK_STAR ||
                                   e->op == TK_AMP  || e->op == TK_PIPE  || e->op == TK_CARET ||
                                   e->op == TK_SHL  || e->op == TK_SHR   || e->op == TK_LT ||
                                   e->op == TK_EQ)) {
                gen_expr(e->rhs, "ALU_B");
                emit("    %s ~> ALU_A", sa);
                if (e->op == TK_PLUS)       emit("    #ALU_ADD ~> %s", dst);
                else if (e->op == TK_MINUS) emit("    #ALU_SUB ~> %s", dst);
                else if (e->op == TK_STAR)  emit("    #ALU_MUL ~> %s", dst);
                else if (e->op == TK_AMP)   emit("    #ALU_AND ~> %s", dst);
                else if (e->op == TK_PIPE)  emit("    #ALU_OR ~> %s", dst);
                else if (e->op == TK_CARET) emit("    #ALU_XOR ~> %s", dst);
                else if (e->op == TK_SHL)   emit("    #ALU_SHL ~> %s", dst);
                else if (e->op == TK_SHR)   emit("    #ALU_ASR ~> %s", dst);
                else if (e->op == TK_LT)    emit("    #ALU_LT ~> %s", dst);
                else if (e->op == TK_EQ)    emit("    #ALU_EQ ~> %s", dst);
                return;
            }
            gen_expr(e->rhs, "RA");
            emit_alu_binop(e->op, sa, "#RA", dst);
            return;
        }
        gen_expr(e->lhs, "RA");
        emit("    PUSH #RA");
        gen_expr(e->rhs, "RA");
        emit("    POP RB");
        emit_alu_binop(e->op, "#RB", "#RA", dst);
        return;
    }
}

#ifdef __MAYN__
static char gen_expr_scratch[256 * 128];
static int gen_expr_depth;
#endif
static void gen_expr(const expr_t *e, const char *dst) {
#ifdef __MAYN__
    if (gen_expr_depth >= 128) die("expression nesting too deep");
    char *scratch = gen_expr_scratch + 256 * gen_expr_depth++;
    gen_expr_impl(e, dst, scratch);
    gen_expr_depth--;
#else
    char scratch[256];
    gen_expr_impl(e, dst, scratch);
#endif
}

static void gen_stmt(stmt_t *s) {
    for (; s; s = s->next) {
        switch (s->kind) {
            case ST_EMPTY: break;
            case ST_EXPR:
                gen_expr(s->e1, (s->e1->kind == EX_ASSIGN || s->e1->kind == EX_POSTINC ||
                                 (s->e1->kind == EX_UNARY && (s->e1->op == TK_INC || s->e1->op == TK_DEC)))
                                ? "DROP" : "RA");
                break;
            case ST_DECL: {
                if (n_locals >= MAX_LOCALS) die("too many locals");
                local_t *l = &locals[n_locals++];
                snprintf(l->name, sizeof(l->name), "%s", s->name);
                l->ctype = s->ctype;
                int esz = type_size(s->ctype);
                if (s->arr_sz > 0) {
                    int total = s->arr_sz * esz;
                    l->is_array = 1;
                    l->arr_sz = s->arr_sz;
                    local_words += total;
                    l->offset = -local_words;
                    if (opt_level < 2) emit("    SP-%d ~> SP", total);
                    for (int k = 0; k < s->n_inits; k++) {
                        char sd[32]; fmt_fp_slot(sd, sizeof(sd), l->offset + k);
                        gen_expr(s->inits[k], sd);
                    }
                } else {
                    l->is_array = 0;
                    l->arr_sz = 0;
                    local_words += esz;
                    l->offset = -local_words;
                    if (esz > 1) {
                        if (opt_level < 2) emit("    SP-%d ~> SP", esz);
                    } else {
                        char sd[32]; fmt_fp_slot(sd, sizeof(sd), l->offset);
                        if (opt_level >= 2) {
                            if (s->e1) gen_expr(s->e1, sd);
                            else       emit("    0 ~> %s", sd);
                        } else {
                            if (s->e1) { emit("    SP-1 ~> SP"); gen_expr(s->e1, sd); }
                            else       emit("    PUSH 0");
                        }
                    }
                }
                break;
            }
            case ST_BLOCK: {
                int sl = n_locals, sw = local_words;
                gen_stmt(s->s1);
                if (opt_level < 2 && local_words > sw) emit("    SP+%d ~> SP", local_words - sw);
                n_locals = sl; local_words = sw;
                break;
            }
            case ST_IF: {
                if (opt_level >= 2 && s->e1->kind == EX_NUM) {
                    if (s->e1->num) gen_stmt(s->s1);
                    else if (s->s2) gen_stmt(s->s2);
                    break;
                }
                int l_else = new_lbl(), l_end = new_lbl();
                gen_branch_if_false(s->e1, l_else);
                gen_stmt(s->s1);
                if (s->s2) {
                    emit("    JMP _L%d", l_end);
                    emit("_L%d:", l_else);
                    gen_stmt(s->s2);
                    emit("_L%d:", l_end);
                } else {
                    emit("_L%d:", l_else);
                }
                break;
            }
            case ST_WHILE: {
                int l_top = new_lbl(), l_end = new_lbl();
                break_stack[loop_depth] = l_end;
                cont_stack[loop_depth]  = l_top;
                loop_words[loop_depth]  = local_words;
                loop_depth++;
                emit("_L%d:", l_top);
                gen_branch_if_false(s->e1, l_end);
                gen_stmt(s->s1);
                emit("    JMP _L%d", l_top);
                emit("_L%d:", l_end);
                loop_depth--;
                break;
            }
            case ST_DOWHILE: {
                int l_top = new_lbl(), l_cond = new_lbl(), l_end = new_lbl();
                break_stack[loop_depth] = l_end;
                cont_stack[loop_depth]  = l_cond;
                loop_words[loop_depth]  = local_words;
                loop_depth++;
                emit("_L%d:", l_top);
                gen_stmt(s->s1);
                emit("_L%d:", l_cond);
                gen_branch_if_false(s->e1, l_end);
                emit("    JMP _L%d", l_top);
                emit("_L%d:", l_end);
                loop_depth--;
                break;
            }
            case ST_FOR: {
                int sl = n_locals, sw = local_words;
                int l_cond = new_lbl(), l_step = new_lbl(), l_end = new_lbl();
                if (s->s1) gen_stmt(s->s1);
                break_stack[loop_depth] = l_end;
                cont_stack[loop_depth]  = l_step;
                loop_words[loop_depth]  = local_words;
                loop_depth++;
                emit("_L%d:", l_cond);
                if (s->e2) gen_branch_if_false(s->e2, l_end);
                gen_stmt(s->s2);
                emit("_L%d:", l_step);
                if (s->e3) gen_expr(s->e3, (s->e3->kind == EX_ASSIGN || s->e3->kind == EX_POSTINC ||
                                            (s->e3->kind == EX_UNARY && (s->e3->op == TK_INC || s->e3->op == TK_DEC)))
                                           ? "DROP" : "RA");
                emit("    JMP _L%d", l_cond);
                emit("_L%d:", l_end);
                loop_depth--;
                if (opt_level < 2 && local_words > sw) emit("    SP+%d ~> SP", local_words - sw);
                n_locals = sl; local_words = sw;
                break;
            }
            case ST_SWITCH: {
                int l_end = new_lbl();
                int l_def = l_end;
                int sw_save = local_words;
                local_words += 1;
                int sw_off = -local_words;
                char sw_slot[32]; fmt_fp_slot(sw_slot, sizeof(sw_slot), sw_off);
                if (opt_level < 2) emit("    SP-1 ~> SP");
                gen_expr(s->e1, sw_slot);

                /* Assign labels to all case/default statements inside switch block */
                for (stmt_t *c = s->s1 ? s->s1->s1 : NULL; c; c = c->next) {
                    if (c->kind == ST_CASE) {
                        c->case_lbl = new_lbl();
                        emit("    ALU_OP ALU_EQ, #%s, %lld, RC", sw_slot, (long long)c->case_val);
                        emit("    JMP_IF #RC, _L%d", c->case_lbl);
                    } else if (c->kind == ST_DEFAULT) {
                        c->case_lbl = new_lbl();
                        l_def = c->case_lbl;
                    }
                }
                emit("    JMP _L%d", l_def);

                break_stack[loop_depth] = l_end;
                cont_stack[loop_depth]  = (loop_depth > 0) ? cont_stack[loop_depth - 1] : l_end;
                loop_words[loop_depth]  = local_words;
                loop_depth++;
                if (s->s1) gen_stmt(s->s1->s1);
                emit("_L%d:", l_end);
                loop_depth--;
                if (opt_level < 2) emit("    SP+1 ~> SP");
                local_words = sw_save;
                break;
            }
            case ST_CASE:
            case ST_DEFAULT:
                emit("_L%d:", s->case_lbl);
                break;
            case ST_BREAK: {
                if (loop_depth <= 0) die("'break' outside loop/switch");
                if (opt_level < 2) {
                    int drop = local_words - loop_words[loop_depth - 1];
                    if (drop > 0) emit("    SP+%d ~> SP", drop);
                }
                emit("    JMP _L%d", break_stack[loop_depth - 1]);
                break;
            }
            case ST_CONTINUE: {
                if (loop_depth <= 0) die("'continue' outside loop");
                if (opt_level < 2) {
                    int drop = local_words - loop_words[loop_depth - 1];
                    if (drop > 0) emit("    SP+%d ~> SP", drop);
                }
                emit("    JMP _L%d", cont_stack[loop_depth - 1]);
                break;
            }
            case ST_RETURN: {
                if (s->e1) gen_expr(s->e1, "RA");
                emit("    JMP _L%d", cur_ret_lbl);
                break;
            }
        }
    }
}

static void emit_runtime(void) {
    emit("// --- MAYN-CC Runtime: Signed Division & Modulo ---");
    emit("__rt_sdiv:");
    emit("    PUSH #RP");
    emit("    PUSH #FP");
    emit("    #SP ~> FP");
    emit("    PUSH 0");
    emit("    PUSH 0");
    emit("    PUSH #FP+3");
    emit("    PUSH #FP+2");
    emit("    PUSH 1");
    emit("    ALU_OP ALU_EQ, #FP-4, 0, RC");
    emit("    JMP_IF #RC, __sdiv_zero");
    emit("    LT #FP-3, 0, RC");
    emit("    JMP_IF #RC, __sdiv_na");
    emit("    JMP __sdiv_ca");
    emit("__sdiv_na:");
    emit("    SUB 0, #FP-3, FP-3");
    emit("    XOR #FP-1, 1, FP-1");
    emit("__sdiv_ca:");
    emit("    LT #FP-4, 0, RC");
    emit("    JMP_IF #RC, __sdiv_nb");
    emit("    JMP __sdiv_sh");
    emit("__sdiv_nb:");
    emit("    SUB 0, #FP-4, FP-4");
    emit("    XOR #FP-1, 1, FP-1");
    emit("__sdiv_sh:");
    emit("    ALU_OP ALU_SHL, #FP-4, 1, RC");
    emit("    LT #FP-3, #RC, RB");
    emit("    JMP_IF #RB, __sdiv_lp");
    emit("    ALU_OP ALU_SHL, #FP-4, 1, RC");
    emit("    LT #RC, #FP-4, RB");
    emit("    JMP_IF #RB, __sdiv_lp");
    emit("    ALU_OP ALU_SHL, #FP-4, 1, FP-4");
    emit("    ALU_OP ALU_SHL, #FP-5, 1, FP-5");
    emit("    JMP __sdiv_sh");
    emit("__sdiv_lp:");
    emit("    JMP_IF #FP-5, __sdiv_step");
    emit("    JMP __sdiv_done");
    emit("__sdiv_step:");
    emit("    LT #FP-3, #FP-4, RC");
    emit("    JMP_IF #RC, __sdiv_skip");
    emit("    SUB #FP-3, #FP-4, FP-3");
    emit("    OR #FP-2, #FP-5, FP-2");
    emit("__sdiv_skip:");
    emit("    ALU_OP ALU_SHR, #FP-4, 1, FP-4");
    emit("    ALU_OP ALU_SHR, #FP-5, 1, FP-5");
    emit("    JMP __sdiv_lp");
    emit("__sdiv_done:");
    emit("    JMP_IF #FP-1, __sdiv_neg");
    emit("    #FP-2 ~> RA");
    emit("    JMP __sdiv_ret");
    emit("__sdiv_neg:");
    emit("    SUB 0, #FP-2, RA");
    emit("    JMP __sdiv_ret");
    emit("__sdiv_zero:");
    emit("    0 ~> RA");
    emit("__sdiv_ret:");
    emit("    #FP ~> SP");
    emit("    POP FP");
    emit("    POP RP");
    emit("    RET");

    emit("__rt_smod:");
    emit("    PUSH #RP");
    emit("    PUSH #FP");
    emit("    #SP ~> FP");
    emit("    PUSH #FP+3");
    emit("    PUSH #FP+2");
    emit("    CALL __rt_sdiv");
    emit("    SP+2 ~> SP");
    emit("    MUL #RA, #FP+2, RB");
    emit("    SUB #FP+3, #RB, RA");
    emit("    #FP ~> SP");
    emit("    POP FP");
    emit("    POP RP");
    emit("    RET");
}

int main(int argc, char **argv) {
    const char *in_path = NULL;
    const char *out_path = NULL;
    const char *soc_path = NULL;
    uint64_t org_addr = 0x40;
    uint64_t sp_addr  = 0xF000;
    int compile_only = 0;
    int asm_only = 0;
    int explicit_org = 0;

#ifdef MAYN_SHRAM_DAEMON
    (void)argc; (void)argv; (void)asm_only; (void)explicit_org;
    sh_libc_init();
    for (;;) {
    int magic = peek(CC_IPC_BASE);
    if (magic == 0xDEAD) halt();
    if (magic != CC_IPC_MAGIC) continue;
    sh_heap_reset();
    n_pp_macros = 0; n_structs = 0; n_typedefs = 0; n_enums = 0;
    n_globals = 0; n_funcs = 0; n_strings = 0;
    asm_lines = NULL; n_asm_lines = 0; cap_asm_lines = 0;
    lbl_seq = 1; mexe_used_div = 0;
    opt_level    = peek(CC_IPC_BASE + 2);
    compile_only = peek(CC_IPC_BASE + 5);
    mexe_mode    = peek(CC_IPC_BASE + 6);
    org_addr     = mexe_mode ? (uint64_t)peek(CC_IPC_BASE + 7) : 0x40;
    in_path      = "<shram>";
#else
#ifdef __MAYN_MEX2__
    sh_libc_init();
    argc = sh_sys3(24, 0, 0, 0);

    for (int i = 0; i < argc && i < 16; i++) {
        const char * raw = (const char *)sh_sys3(25, i, 0, 0);
        char *dst = &mex_abuf[i * 64];
        if (raw) { strncpy(dst, raw, 63); dst[63] = '\0'; }
        else dst[0] = '\0';
        mex_av[i] = dst;
    }
    argv = mex_av;
    soc_path = "/include/maynix/soc.masm";
#else
    (void)explicit_org;
    (void)asm_only;
#endif
    const char *cli_defs[16];
    int n_cli_defs = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) out_path = argv[++i];
        else if (strcmp(argv[i], "-c") == 0) compile_only = 1;
        else if (strcmp(argv[i], "-S") == 0) asm_only = 1;
        else if (strcmp(argv[i], "--mexe") == 0) mexe_mode = 1;
        else if (strcmp(argv[i], "--org") == 0 && i + 1 < argc) { org_addr = strtoull(argv[++i], NULL, 0); explicit_org = 1; }
        else if (strcmp(argv[i], "--sp") == 0 && i + 1 < argc) sp_addr = strtoull(argv[++i], NULL, 0);
        else if (strcmp(argv[i], "--soc") == 0 && i + 1 < argc) soc_path = argv[++i];
        else if (argv[i][0] == '-' && argv[i][1] == 'D' && argv[i][2] != '\0') {
            if (n_cli_defs < 16) cli_defs[n_cli_defs++] = argv[i] + 2;
        }
        else if (strcmp(argv[i], "-O0") == 0) opt_level = 0;
        else if (strcmp(argv[i], "-O1") == 0) opt_level = 1;
        else if (strcmp(argv[i], "-O2") == 0) opt_level = 2;
        else if (argv[i][0] == '-') {
            fprintf(stderr, "Usage: %s [-c] [-S] [--mexe] [-O0|-O2] [--org addr] [--sp addr] [--soc path] [-o out] input.c\n", argv[0]);
            return 1;
        } else {
            in_path = argv[i];
        }
    }
    if (!in_path) {
        fprintf(stderr, "Usage: %s [-c] [-S] [--mexe] [-O0|-O2] [--org addr] [--sp addr] [--soc path] [-o out] input.c\n", argv[0]);
        return 1;
    }
#endif

#ifdef __MAYN_MEX2__
    int mex2_driver = 0;
    const char *final_out = out_path;
    const char *masm_out = out_path;
    if (!asm_only) {
        int is_asm_ext = 0;
        if (out_path) {
            size_t ol = strlen(out_path);
            if ((ol > 5 && strcmp(out_path + ol - 5, ".masm") == 0) ||
                (ol > 2 && strcmp(out_path + ol - 2, ".s") == 0)) is_asm_ext = 1;
        }
        if (!is_asm_ext) {
            mex2_driver = 1;
            if (!explicit_org) mexe_mode = 1;
            if (!final_out) final_out = compile_only ? "out.mo" : "a.out";
            masm_out = "/tmp/_cc_tmp.masm";
        }
    }
#endif

    pp_macros   = calloc(MAX_MACROS,   sizeof(macro_t));
    structs     = calloc(MAX_STRUCTS,  sizeof(struct_def_t));
#ifdef __MAYN32__
    pp_define("__MAYN32__", "1");
#endif
#ifdef __MAYN64__
    pp_define("__MAYN64__", "1");
#endif
#ifdef __MAYN_MEX2__
    if (mex2_driver && !explicit_org) pp_define("__MAYN_MEX2__", "1");
#endif
#ifndef MAYN_SHRAM_DAEMON
    for (int i = 0; i < n_cli_defs; i++) {
        char dname[64];
        const char *eq = strchr(cli_defs[i], '=');
        if (eq) {
            size_t kl = (size_t)(eq - cli_defs[i]);
            if (kl > 63) kl = 63;
            memcpy(dname, cli_defs[i], kl); dname[kl] = '\0';
            pp_define(dname, eq + 1);
        } else {
            strncpy(dname, cli_defs[i], 63); dname[63] = '\0';
            pp_define(dname, "1");
        }
    }
#endif
    typedefs    = calloc(MAX_TYPEDEFS, sizeof(typedef_t));
    enum_consts = calloc(MAX_ENUMS,    sizeof(enum_const_t));
    globals     = calloc(MAX_GLOBALS,  sizeof(global_t));
    funcs       = calloc(MAX_FUNCS,    sizeof(func_t));
    strings     = calloc(MAX_STRINGS,  sizeof(str_lit_t));
    locals      = calloc(MAX_LOCALS,   sizeof(local_t));
    if (!pp_macros || !structs || !typedefs || !enum_consts ||
        !globals || !funcs || !strings || !locals) die("out of memory");

    pp_define("__MAYN__", "1");
    sbuf_t pp;
    memset(&pp, 0, sizeof(pp));
    preprocess_file(&pp, in_path, 0);

    src_buf = pp.data ? pp.data : "";
    src_pos = 0; src_line = 1;
    next_tok();
    while (cur_tok.kind != TK_EOF) parse_top();
    free(pp.data);
    pp.data = NULL;

    for (int i = 0; i < n_funcs; i++) if (!funcs[i].is_proto) opt_stmt(funcs[i].body);

    emit("// Generated by maynix_cc (-O%d%s) from %s", opt_level, compile_only ? " -c" : (mexe_mode ? " --mexe" : ""), in_path);
    if (!compile_only && !mexe_mode) {
        emit(".org 0");
        emit(".word _start");
    }
    emit(".include \"%s\"", soc_path ? soc_path : ((out_path && strchr(out_path, '/')) ? "../std/soc.masm" : "std/soc.masm"));
    if (mexe_mode && !compile_only) {
        emit(".org 0x%llx", (unsigned long long)org_addr);
        emit("_mexe_entry:");
        emit("    PUSH #RP");
        emit("    PUSH 0");
        emit("    PUSH 0");
        emit("    CALL fn_main");
        emit("    SP+2 ~> SP");
        emit("    POP RP");
        emit("    RET");
    } else if (!compile_only) {
        emit(".org 0x%llx", (unsigned long long)org_addr);
        emit("_start:");
        emit("    0x%llx ~> SP", (unsigned long long)sp_addr);
        emit("    0x%llx ~> FP", (unsigned long long)sp_addr);
        emit("    PUSH 0");
        emit("    PUSH 0");
        emit("    CALL fn_main");
        emit("    HALT");
    }

    for (int i = 0; i < n_funcs; i++) {
        func_t *fn = &funcs[i];
        if (fn->is_proto || !fn->body) continue;
        n_locals = 0;
        local_words = 0;
        for (int p = 0; p < fn->nparams; p++) {
            local_t *l = &locals[n_locals++];
            snprintf(l->name, sizeof(l->name), "%s", fn->params[p]);
            l->ctype    = fn->ptypes[p];
            l->offset   = fn->is_variadic ? (2 + p) : (2 + (fn->nparams - 1 - p));
            l->is_array = 0;
        }
        cur_ret_lbl = new_lbl();
        max_local_words = (opt_level >= 2) ? compute_max_locals(fn->body, 0) : 0;
        if (compile_only && fn->is_static) emit(".local fn_%s", fn->name);
        emit("\nfn_%s:", fn->name);
        emit("    PUSH #RP");
        emit("    PUSH #FP");
        emit("    #SP ~> FP");
        if (max_local_words > 0) emit("    SP-%d ~> SP", max_local_words);
        gen_stmt(fn->body);
        free_stmt(fn->body);
        fn->body = NULL;
        emit("_L%d:", cur_ret_lbl);
        emit("    #FP ~> SP");
        emit("    POP FP");
        emit("    POP RP");
        emit("    RET");
    }

    if (mexe_mode) {
        if (mexe_used_div) {
            emit("__rt_sdiv:");
            emit("    PUSH #RP");
            emit("    PUSH 19");
            emit("    PUSH #SP+4");
            emit("    PUSH #SP+4");
            emit("    PUSH 0");
            if (pp_find("__MAYN32__") != NULL) emit("    #0x100011 ~> IP");
            else emit("    #0x1000000000011 ~> IP");
            emit("    SP+4 ~> SP");
            emit("    POP RP");
            emit("    RET");
            emit("__rt_smod:");
            emit("    PUSH #RP");
            emit("    PUSH 20");
            emit("    PUSH #SP+4");
            emit("    PUSH #SP+4");
            emit("    PUSH 0");
            if (pp_find("__MAYN32__") != NULL) emit("    #0x100011 ~> IP");
            else emit("    #0x1000000000011 ~> IP");
            emit("    SP+4 ~> SP");
            emit("    POP RP");
            emit("    RET");
        }
    } else if (!compile_only) emit_runtime();

    if (n_globals > 0 || n_strings > 0) {
        emit("\n// --- Globals & String Literals ---");
        for (int i = 0; i < n_globals; i++) {
            if (globals[i].is_extern) continue;
            if (compile_only && globals[i].is_static) emit(".local _g_%s", globals[i].name);
            emit("_g_%s:", globals[i].name);
            int total = globals[i].size * type_size(globals[i].ctype);
            if (globals[i].n_inits == 0 && total > 4) {
                emit("    .space %d", total);
            } else {
                int emitted = globals[i].n_inits;
                if (emitted > total) emitted = total;
                for (int k = 0; k < emitted; k++) {
                    emit("    .word %lld", (long long)globals[i].inits[k]);
                }
                int rem = total - emitted;
                if (rem > 4) {
                    emit("    .space %d", rem);
                } else {
                    for (int k = 0; k < rem; k++) emit("    .word 0");
                }
            }
        }
        for (int i = 0; i < n_strings; i++) {
            emit("%s:", strings[i].label);
            for (const char *p = strings[i].data; *p; p++) emit("    .word %d", (unsigned char)*p);
            emit("    .word 0");
        }
    }

    peephole_optimize();

#ifdef MAYN_SHRAM_DAEMON
    int out_pos = 0;
    for (int i = 0; i < n_asm_lines; i++) {
        if (asm_lines[i]) {
            const char *s = asm_lines[i];
            while (*s) { poke(CC_OUT_BASE + out_pos, *s); out_pos++; s++; }
            poke(CC_OUT_BASE + out_pos, '\n'); out_pos++;
        }
    }
    poke(CC_OUT_BASE + out_pos, 0);
    poke(CC_IPC_BASE + 4, out_pos);
    poke(CC_IPC_BASE + 1, 0);
    poke(CC_IPC_BASE, 0);
    } /* daemon loop */
    return 0;
#else
#ifdef __MAYN_MEX2__
    const char *write_target = masm_out;
#else
    const char *write_target = out_path;
#endif
    FILE *out = write_target ? fopen(write_target, "wb") : stdout;
    if (!out) { perror(write_target); return 1; }
    for (int i = 0; i < n_asm_lines; i++) {
        if (asm_lines[i]) {
            fputs(asm_lines[i], out);
            fputc('\n', out);
            free(asm_lines[i]);
        }
    }
    if (write_target) fclose(out);
    free(asm_lines);
    if (pp.data) free(pp.data);

#ifdef __MAYN_MEX2__
    if (mex2_driver) {
        sh_heap_reset();
        char cmd[192];
        int st[4];
        int as_opt = (opt_level > 0) ? 2 : 0;
        if (compile_only) {
            sh_sys3(6, (int)final_out, 0, 0);
            snprintf(cmd, sizeof(cmd), "/bin/as -c -O%d -o %s %s", as_opt, final_out, masm_out);
            sh_sys3(40, (int)cmd, 0, 0);
            sh_sys3(6, (int)masm_out, 0, 0);
            if (sh_sys3(21, (int)final_out, (int)st, 0) < 0) return 1;
            return 0;
        }
        sh_sys3(6, (int)"/tmp/_cc_tmp.mo", 0, 0);
        snprintf(cmd, sizeof(cmd), "/bin/as -c -O%d -o /tmp/_cc_tmp.mo %s", as_opt, masm_out);
        sh_sys3(40, (int)cmd, 0, 0);
        sh_sys3(6, (int)masm_out, 0, 0);
        if (sh_sys3(21, (int)"/tmp/_cc_tmp.mo", (int)st, 0) < 0) return 1;
        sh_sys3(6, (int)final_out, 0, 0);
        if (explicit_org) {
            snprintf(cmd, sizeof(cmd), "/bin/ld -f bin --org 0x%x --entry _start -o %s /tmp/_cc_tmp.mo", (int)org_addr, final_out);
        } else {
            snprintf(cmd, sizeof(cmd), "/bin/ld -o %s /tmp/_cc_tmp.mo", final_out);
        }
        sh_sys3(40, (int)cmd, 0, 0);
        sh_sys3(6, (int)"/tmp/_cc_tmp.mo", 0, 0);
        if (sh_sys3(21, (int)final_out, (int)st, 0) < 0) return 1;
    }
#endif
    return 0;
#endif
}
