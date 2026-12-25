#ifndef MAYNIX_CC_H
#define MAYNIX_CC_H

#include "../include/maynix/hw.h"
#include "../include/maynix/syscall.h"
#include "../include/maynix/exec.h"
#include "../include/libc/string.h"
#include "../kernel/fs.h"
#include "../kernel/io.h"

/* ============================================================================
 * MAYNIX Self-Hosting On-Chip Native C Compiler (`cc`)
 *   Compiles C source from MFS directly into a native 64-bit or 32-bit MEXE
 *   executable saved into MFS (e.g., `cc /src/hello.c -o /bin/hello`).
 *
 *   Supported C features:
 *     - `int main() { ... }`
 *     - Local variables (`int x;`, `int x = expr;`), assignments (`x = expr;`)
 *     - String literals (`"Hello\n"`) embedded in the MEXE data tail
 *     - Expressions: + - * & | ^ << >> == != < <= > >= unary - ! (expr)
 *     - Control flow: if (...) ... [else ...], while (...) ..., return expr;
 *     - Kernel syscalls: puts(s), putint(n), putc(c), getc(), getpid(),
 *                        ticks(), syscall(num, a0, a1, a2)
 * ============================================================================ */

#define MX_IP 0
#define MX_RP 1
#define MX_SP 2
#define MX_FP 3
#define MX_RA 4
#define MX_RB 5
#define MX_RC 6
#define MX_SW 7

#define MX_REL_SP 5
#define MX_REL_FP 4
#define MX_REL_RA 3
#define MX_REL_RB 2

int *g_cc_out;
int  g_cc_cap;
int  g_cc_len;
int  g_cc_is64;
int  g_cc_err;

/* Embedded string pool (patched after code generation) */
#define CC_MAX_STRS 8
#define CC_STR_POOL 160
char g_cc_str_pool[CC_STR_POOL];
int  g_cc_str_len;
int  g_cc_str_patch[CC_MAX_STRS];
int  g_cc_str_off[CC_MAX_STRS];
int  g_cc_nstrs;

static void cc_w(int w) {
    if (g_cc_len < g_cc_cap) g_cc_out[g_cc_len++] = w;
    else g_cc_err = 1;
}

static void cc_swi1(int drs, int srs, int lit, int dst, int src) {
    int one = 1;
    if (g_cc_is64) {
        int m24 = (1 << 24) - 1;
        int m32 = ((one << 31) << 1) - 1;
        int w = (one << 63) | (drs << 60) | (srs << 57) | (lit << 56) |
                ((dst & m24) << 32) | (src & m32);
        cc_w(w);
    } else {
        int w = (one << 31) | (drs << 28) | (srs << 25) | (lit << 24) |
                ((dst & 4095) << 12) | (src & 4095);
        cc_w(w);
    }
}

static int cc_swi0(int drs, int srs, int lit, int dst, int src) {
    int one = 1;
    if (g_cc_is64) {
        int m56 = (one << 56) - 1;
        int w = (drs << 60) | (srs << 57) | (lit << 56) | (dst & m56);
        cc_w(w);
    } else {
        int m24 = (1 << 24) - 1;
        int w = (drs << 28) | (srs << 25) | (lit << 24) | (dst & m24);
        cc_w(w);
    }
    int slot = g_cc_len;
    cc_w(src);
    return slot;
}

static void cc_push_ra(void) {
    cc_swi1(0, MX_REL_SP, 0, MX_SP, -1);
    cc_swi1(MX_REL_SP, 0, 1, 0, MX_RA);
}

static void cc_pop_reg(int r) {
    cc_swi1(0, MX_REL_SP, 1, r, 0);
    cc_swi1(0, MX_REL_SP, 0, MX_SP, 1);
}

static void cc_imm_ra(int v) {
    if (v >= -2048 && v <= 2047) cc_swi1(0, 0, 0, MX_RA, v);
    else                         cc_swi0(0, 0, 0, MX_RA, v);
}

/* Emit a native kernel syscall: args (num, a0, a1, a2) must already be pushed */
static void cc_emit_syscall_call(void) {
    /* #MAYNIX_ABI_SYS_ADDR ~> IP (automatically saves return addr in RP!) */
    cc_swi0(0, 0, 1, MX_IP, MAYNIX_ABI_SYS_ADDR);
    /* Clean up 4 pushed arguments */
    cc_swi1(0, MX_REL_SP, 0, MX_SP, 4);
}

/* ---- Lexer ---- */
enum MxTok {
    MT_EOF = 0, MT_ID, MT_NUM, MT_STR,
    MT_INT, MT_IF, MT_ELSE, MT_WHILE, MT_RETURN,
    MT_LPAREN, MT_RPAREN, MT_LBRACE, MT_RBRACE, MT_SEMI, MT_COMMA,
    MT_ASSIGN, MT_PLUS, MT_MINUS, MT_STAR,
    MT_AMP, MT_PIPE, MT_CARET, MT_SHL, MT_SHR,
    MT_EQ, MT_NE, MT_LT, MT_LE, MT_GT, MT_GE, MT_BANG
};

const char *g_cc_src;
int  g_cc_pos;
int  g_cc_tok;
int  g_cc_val;
char g_cc_ident[24];
char g_cc_strbuf[64];

static void cc_next(void) {
    while (g_cc_src[g_cc_pos]) {
        char c = g_cc_src[g_cc_pos];
        if (k_isspace(c)) { g_cc_pos++; continue; }
        if (c == '/' && g_cc_src[g_cc_pos + 1] == '/') {
            while (g_cc_src[g_cc_pos] && g_cc_src[g_cc_pos] != '\n') g_cc_pos++;
            continue;
        }
        break;
    }
    char c = g_cc_src[g_cc_pos];
    if (!c) { g_cc_tok = MT_EOF; return; }
    if (c == '"') {
        g_cc_pos++;
        int n = 0;
        while (g_cc_src[g_cc_pos] && g_cc_src[g_cc_pos] != '"') {
            char ch = g_cc_src[g_cc_pos++];
            if (ch == '\\' && g_cc_src[g_cc_pos]) {
                char esc = g_cc_src[g_cc_pos++];
                if (esc == 'n') ch = '\n';
                else if (esc == 't') ch = '\t';
                else if (esc == '\\') ch = '\\';
                else if (esc == '"') ch = '"';
                else ch = esc;
            }
            if (n < 63) g_cc_strbuf[n++] = ch;
        }
        g_cc_strbuf[n] = 0;
        if (g_cc_src[g_cc_pos] == '"') g_cc_pos++;
        g_cc_tok = MT_STR;
        return;
    }
    if (k_isdigit(c)) {
        int v = 0;
        while (k_isdigit(g_cc_src[g_cc_pos])) {
            v = v * 10 + (g_cc_src[g_cc_pos] - '0');
            g_cc_pos++;
        }
        g_cc_val = v;
        g_cc_tok = MT_NUM;
        return;
    }
    if (k_isalpha(c)) {
        int n = 0;
        while (k_isalnum(g_cc_src[g_cc_pos])) {
            if (n < 23) g_cc_ident[n++] = g_cc_src[g_cc_pos];
            g_cc_pos++;
        }
        g_cc_ident[n] = 0;
        if (k_strcmp(g_cc_ident, "int") == 0)         g_cc_tok = MT_INT;
        else if (k_strcmp(g_cc_ident, "if") == 0)     g_cc_tok = MT_IF;
        else if (k_strcmp(g_cc_ident, "else") == 0)   g_cc_tok = MT_ELSE;
        else if (k_strcmp(g_cc_ident, "while") == 0)  g_cc_tok = MT_WHILE;
        else if (k_strcmp(g_cc_ident, "return") == 0) g_cc_tok = MT_RETURN;
        else g_cc_tok = MT_ID;
        return;
    }
    char c2 = g_cc_src[g_cc_pos + 1];
    if (c == '=' && c2 == '=') { g_cc_pos += 2; g_cc_tok = MT_EQ;  return; }
    if (c == '!' && c2 == '=') { g_cc_pos += 2; g_cc_tok = MT_NE;  return; }
    if (c == '<' && c2 == '=') { g_cc_pos += 2; g_cc_tok = MT_LE;  return; }
    if (c == '>' && c2 == '=') { g_cc_pos += 2; g_cc_tok = MT_GE;  return; }
    if (c == '<' && c2 == '<') { g_cc_pos += 2; g_cc_tok = MT_SHL; return; }
    if (c == '>' && c2 == '>') { g_cc_pos += 2; g_cc_tok = MT_SHR; return; }
    g_cc_pos++;
    if (c == '(') g_cc_tok = MT_LPAREN;
    else if (c == ')') g_cc_tok = MT_RPAREN;
    else if (c == '{') g_cc_tok = MT_LBRACE;
    else if (c == '}') g_cc_tok = MT_RBRACE;
    else if (c == ';') g_cc_tok = MT_SEMI;
    else if (c == ',') g_cc_tok = MT_COMMA;
    else if (c == '=') g_cc_tok = MT_ASSIGN;
    else if (c == '+') g_cc_tok = MT_PLUS;
    else if (c == '-') g_cc_tok = MT_MINUS;
    else if (c == '*') g_cc_tok = MT_STAR;
    else if (c == '&') g_cc_tok = MT_AMP;
    else if (c == '|') g_cc_tok = MT_PIPE;
    else if (c == '^') g_cc_tok = MT_CARET;
    else if (c == '<') g_cc_tok = MT_LT;
    else if (c == '>') g_cc_tok = MT_GT;
    else if (c == '!') g_cc_tok = MT_BANG;
    else { g_cc_err = 1; g_cc_tok = MT_EOF; }
}

static void cc_expect(int t) {
    if (g_cc_tok == t) cc_next();
    else g_cc_err = 1;
}

/* ---- Local Symbol Table ---- */
#define CC_MAX_LOCALS 16
char g_cc_lvars[256]; /* 16 * 16 */
int  g_cc_nvars;

static int cc_find_var(const char *nm) {
    int i;
    for (i = 0; i < g_cc_nvars; i++) {
        if (k_strcmp(&g_cc_lvars[i * 16], nm) == 0) return i + 1;
    }
    return -1;
}

static int cc_add_var(const char *nm) {
    int ex = cc_find_var(nm);
    if (ex > 0) return ex;
    if (g_cc_nvars >= CC_MAX_LOCALS) { g_cc_err = 1; return 1; }
    k_strncpy(&g_cc_lvars[g_cc_nvars * 16], nm, 16);
    g_cc_nvars++;
    return g_cc_nvars;
}

static void cc_expr(void);

static void cc_emit_sys1(int sysno) {
    /* Evaluate 1 arg into RA, then call ksys_dispatch(sysno, RA, 0, 0) */
    cc_expect(MT_LPAREN);
    cc_expr();
    cc_expect(MT_RPAREN);
    cc_swi1(0, 0, 1, MX_RB, MX_RA); /* RB = arg0 */
    cc_imm_ra(sysno); cc_push_ra();
    cc_swi1(0, 0, 1, MX_RA, MX_RB); cc_push_ra();
    cc_imm_ra(0); cc_push_ra();
    cc_imm_ra(0); cc_push_ra();
    cc_emit_syscall_call();
}

static void cc_emit_sys0(int sysno) {
    cc_expect(MT_LPAREN);
    cc_expect(MT_RPAREN);
    cc_imm_ra(sysno); cc_push_ra();
    cc_imm_ra(0); cc_push_ra();
    cc_imm_ra(0); cc_push_ra();
    cc_imm_ra(0); cc_push_ra();
    cc_emit_syscall_call();
}

static void cc_primary(void) {
    if (g_cc_tok == MT_NUM) {
        cc_imm_ra(g_cc_val);
        cc_next();
        return;
    }
    if (g_cc_tok == MT_STR) {
        int off = g_cc_str_len;
        int i = 0;
        while (g_cc_strbuf[i] && g_cc_str_len < CC_STR_POOL - 1) {
            g_cc_str_pool[g_cc_str_len++] = g_cc_strbuf[i++];
        }
        g_cc_str_pool[g_cc_str_len++] = 0;
        int patch_slot = cc_swi0(0, 0, 0, MX_RA, 0);
        if (g_cc_nstrs < CC_MAX_STRS) {
            g_cc_str_patch[g_cc_nstrs] = patch_slot;
            g_cc_str_off[g_cc_nstrs] = off;
            g_cc_nstrs++;
        } else {
            g_cc_err = 1;
        }
        cc_next();
        return;
    }
    if (g_cc_tok == MT_LPAREN) {
        cc_next();
        cc_expr();
        cc_expect(MT_RPAREN);
        return;
    }
    if (g_cc_tok == MT_MINUS) {
        cc_next();
        cc_primary();
        cc_swi1(0, 0, 0, 16, 0);
        cc_swi1(0, 0, 1, 17, MX_RA);
        cc_swi1(0, 0, 1, MX_RA, 21);
        return;
    }
    if (g_cc_tok == MT_BANG) {
        cc_next();
        cc_primary();
        cc_swi1(0, 0, 1, 16, MX_RA);
        cc_swi1(0, 0, 0, 17, 0);
        cc_swi1(0, 0, 1, MX_RA, 29);
        return;
    }
    if (g_cc_tok == MT_ID) {
        char nm[24];
        k_strncpy(nm, g_cc_ident, 24);
        cc_next();
        if (g_cc_tok == MT_LPAREN) {
            if (k_strcmp(nm, "puts") == 0)        { cc_emit_sys1(SYS_PUTS); return; }
            if (k_strcmp(nm, "putint") == 0)      { cc_emit_sys1(SYS_PUTINT); return; }
            if (k_strcmp(nm, "putc") == 0)        { cc_emit_sys1(SYS_PUTC); return; }
            if (k_strcmp(nm, "getc") == 0)        { cc_emit_sys0(SYS_GETC); return; }
            if (k_strcmp(nm, "getpid") == 0)      { cc_emit_sys0(SYS_GETPID); return; }
            if (k_strcmp(nm, "ticks") == 0)       { cc_emit_sys0(SYS_TICKS); return; }
            if (k_strcmp(nm, "sync") == 0)        { cc_emit_sys0(SYS_SYNC); return; }
            if (k_strcmp(nm, "syscall") == 0) {
                cc_expect(MT_LPAREN);
                cc_expr(); cc_push_ra(); cc_expect(MT_COMMA);
                cc_expr(); cc_push_ra(); cc_expect(MT_COMMA);
                cc_expr(); cc_push_ra(); cc_expect(MT_COMMA);
                cc_expr(); cc_push_ra(); cc_expect(MT_RPAREN);
                cc_emit_syscall_call();
                return;
            }
            g_cc_err = 1;
            return;
        }
        int slot = cc_find_var(nm);
        if (slot < 0) { g_cc_err = 1; return; }
        cc_swi1(0, MX_REL_FP, 1, MX_RA, -slot);
        return;
    }
    g_cc_err = 1;
}

static void cc_emit_alu_bin(int alu_addr) {
    cc_pop_reg(MX_RB);
    cc_swi1(0, 0, 1, 16, MX_RB);
    cc_swi1(0, 0, 1, 17, MX_RA);
    cc_swi1(0, 0, 1, MX_RA, alu_addr);
}

static void cc_mul(void) {
    cc_primary();
    while (g_cc_tok == MT_STAR) {
        cc_next();
        cc_push_ra();
        cc_primary();
        cc_emit_alu_bin(22);
    }
}

static void cc_add(void) {
    cc_mul();
    while (g_cc_tok == MT_PLUS || g_cc_tok == MT_MINUS) {
        int alu = (g_cc_tok == MT_PLUS) ? 20 : 21;
        cc_next();
        cc_push_ra();
        cc_mul();
        cc_emit_alu_bin(alu);
    }
}

static void cc_shift(void) {
    cc_add();
    while (g_cc_tok == MT_SHL || g_cc_tok == MT_SHR) {
        int alu = (g_cc_tok == MT_SHL) ? 26 : 28;
        cc_next();
        cc_push_ra();
        cc_add();
        cc_emit_alu_bin(alu);
    }
}

static void cc_rel(void) {
    cc_shift();
    while (g_cc_tok == MT_LT || g_cc_tok == MT_LE || g_cc_tok == MT_GT || g_cc_tok == MT_GE ||
           g_cc_tok == MT_EQ || g_cc_tok == MT_NE) {
        int t = g_cc_tok;
        cc_next();
        cc_push_ra();
        cc_shift();
        if (t == MT_EQ)      cc_emit_alu_bin(29);
        else if (t == MT_LT) cc_emit_alu_bin(30);
        else if (t == MT_NE) {
            cc_emit_alu_bin(29);
            cc_swi1(0, 0, 1, 16, MX_RA);
            cc_swi1(0, 0, 0, 17, 0);
            cc_swi1(0, 0, 1, MX_RA, 29);
        } else if (t == MT_GT) {
            cc_pop_reg(MX_RB);
            cc_swi1(0, 0, 1, 16, MX_RA);
            cc_swi1(0, 0, 1, 17, MX_RB);
            cc_swi1(0, 0, 1, MX_RA, 30);
        } else if (t == MT_LE) {
            cc_pop_reg(MX_RB);
            cc_swi1(0, 0, 1, 16, MX_RA);
            cc_swi1(0, 0, 1, 17, MX_RB);
            cc_swi1(0, 0, 1, 16, 30);
            cc_swi1(0, 0, 0, 17, 0);
            cc_swi1(0, 0, 1, MX_RA, 29);
        } else if (t == MT_GE) {
            cc_emit_alu_bin(30);
            cc_swi1(0, 0, 1, 16, MX_RA);
            cc_swi1(0, 0, 0, 17, 0);
            cc_swi1(0, 0, 1, MX_RA, 29);
        }
    }
}

static void cc_bit(void) {
    cc_rel();
    while (g_cc_tok == MT_AMP || g_cc_tok == MT_PIPE || g_cc_tok == MT_CARET) {
        int alu = (g_cc_tok == MT_AMP) ? 23 : ((g_cc_tok == MT_PIPE) ? 24 : 25);
        cc_next();
        cc_push_ra();
        cc_rel();
        cc_emit_alu_bin(alu);
    }
}

static void cc_expr(void) { cc_bit(); }

static void cc_emit_epilogue(void) {
    cc_swi1(0, 0, 1, MX_SP, MX_FP);
    cc_pop_reg(MX_FP);
    cc_pop_reg(MX_RP);
    cc_swi1(0, 0, 1, MX_IP, MX_RP);
}

static void cc_stmt(void);

static void cc_block(void) {
    cc_expect(MT_LBRACE);
    while (g_cc_tok != MT_RBRACE && g_cc_tok != MT_EOF && !g_cc_err) {
        cc_stmt();
    }
    cc_expect(MT_RBRACE);
}

static void cc_stmt(void) {
    if (g_cc_tok == MT_LBRACE) { cc_block(); return; }
    if (g_cc_tok == MT_SEMI)   { cc_next(); return; }
    if (g_cc_tok == MT_INT) {
        cc_next();
        if (g_cc_tok != MT_ID) { g_cc_err = 1; return; }
        int slot = cc_add_var(g_cc_ident);
        cc_next();
        if (g_cc_tok == MT_ASSIGN) {
            cc_next();
            cc_expr();
            cc_swi1(MX_REL_FP, 0, 1, -slot, MX_RA);
        } else {
            cc_swi1(MX_REL_FP, 0, 0, -slot, 0);
        }
        cc_expect(MT_SEMI);
        return;
    }
    if (g_cc_tok == MT_RETURN) {
        cc_next();
        if (g_cc_tok != MT_SEMI) cc_expr();
        else cc_imm_ra(0);
        cc_expect(MT_SEMI);
        cc_emit_epilogue();
        return;
    }
    if (g_cc_tok == MT_IF) {
        cc_next();
        cc_expect(MT_LPAREN);
        cc_expr();
        cc_expect(MT_RPAREN);
        cc_swi1(0, 0, 1, MX_RC, MX_RA);
        int patch_t = cc_swi0(0, 0, 0, MX_RA, 0);
        int patch_f = cc_swi0(0, 0, 0, MX_RB, 0);
        cc_swi1(0, 0, 1, MX_IP, MX_SW);
        g_cc_out[patch_t] = (int)(g_cc_out + g_cc_len);
        cc_stmt();
        if (g_cc_tok == MT_ELSE) {
            int patch_end = cc_swi0(0, 0, 0, MX_IP, 0);
            g_cc_out[patch_f] = (int)(g_cc_out + g_cc_len);
            cc_next();
            cc_stmt();
            g_cc_out[patch_end] = (int)(g_cc_out + g_cc_len);
        } else {
            g_cc_out[patch_f] = (int)(g_cc_out + g_cc_len);
        }
        return;
    }
    if (g_cc_tok == MT_WHILE) {
        cc_next();
        int loop_addr = (int)(g_cc_out + g_cc_len);
        cc_expect(MT_LPAREN);
        cc_expr();
        cc_expect(MT_RPAREN);
        cc_swi1(0, 0, 1, MX_RC, MX_RA);
        int patch_body = cc_swi0(0, 0, 0, MX_RA, 0);
        int patch_exit = cc_swi0(0, 0, 0, MX_RB, 0);
        cc_swi1(0, 0, 1, MX_IP, MX_SW);
        g_cc_out[patch_body] = (int)(g_cc_out + g_cc_len);
        cc_stmt();
        cc_swi0(0, 0, 0, MX_IP, loop_addr);
        g_cc_out[patch_exit] = (int)(g_cc_out + g_cc_len);
        return;
    }
    if (g_cc_tok == MT_ID) {
        int saved_pos = g_cc_pos;
        char nm[24];
        k_strncpy(nm, g_cc_ident, 24);
        cc_next();
        if (g_cc_tok == MT_ASSIGN) {
            int slot = cc_find_var(nm);
            if (slot < 0) { g_cc_err = 1; return; }
            cc_next();
            cc_expr();
            cc_swi1(MX_REL_FP, 0, 1, -slot, MX_RA);
            cc_expect(MT_SEMI);
            return;
        }
        /* Rewind and parse as expression statement (e.g. puts("hi");) */
        g_cc_pos = saved_pos;
        k_strncpy(g_cc_ident, nm, 24);
        g_cc_tok = MT_ID;
        cc_expr();
        cc_expect(MT_SEMI);
        return;
    }
    cc_expr();
    cc_expect(MT_SEMI);
}

/* Compile C source in `src_text` into MEXE binary in MFS inode `out_ino`.
 * Returns total MEXE words written, or -1 on error. */
static int maynix_cc_compile(const char *src_text, int out_ino) {
    int *img = mfs_slot_ptr(g_inodes[out_ino].slot);
    g_cc_out  = img + MEXE_HDR_WORDS;
    g_cc_cap  = MFS_DATA_CAP - MEXE_HDR_WORDS;
    g_cc_len  = 0;
    g_cc_err  = 0;
    g_cc_nvars = 0;
    g_cc_nstrs = 0;
    g_cc_str_len = 0;
    g_cc_is64 = hw_is_64bit();
    g_cc_src  = src_text;
    g_cc_pos  = 0;

    /* Prologue: PUSH #RP; PUSH #FP; #SP ~> FP; SP-16 ~> SP */
    cc_swi1(0, MX_REL_SP, 0, MX_SP, -1);
    cc_swi1(MX_REL_SP, 0, 1, 0, MX_RP);
    cc_swi1(0, MX_REL_SP, 0, MX_SP, -1);
    cc_swi1(MX_REL_SP, 0, 1, 0, MX_FP);
    cc_swi1(0, 0, 1, MX_FP, MX_SP);
    cc_swi1(0, MX_REL_SP, 0, MX_SP, -CC_MAX_LOCALS);

    cc_next();
    if (g_cc_tok == MT_INT) {
        cc_next();
        if (g_cc_tok == MT_ID && k_strcmp(g_cc_ident, "main") == 0) {
            cc_next();
            cc_expect(MT_LPAREN);
            cc_expect(MT_RPAREN);
        }
    }
    if (g_cc_tok == MT_LBRACE) cc_block();
    else {
        while (g_cc_tok != MT_EOF && !g_cc_err) cc_stmt();
    }

    cc_imm_ra(0);
    cc_emit_epilogue();

    /* Append string data words right after code & patch string addresses */
    int str_base_idx = g_cc_len;
    int i;
    for (i = 0; i < g_cc_str_len; i++) {
        cc_w(g_cc_str_pool[i]);
    }
    for (i = 0; i < g_cc_nstrs; i++) {
        int addr = (int)(g_cc_out + str_base_idx + g_cc_str_off[i]);
        g_cc_out[g_cc_str_patch[i]] = addr;
    }

    if (g_cc_err) return -1;

    /* Write MEXE header */
    img[0] = MEXE_MAGIC;
    img[1] = g_cc_is64 ? 64 : 32;
    img[2] = 0; /* entry_off */
    img[3] = g_cc_len;
    g_inodes[out_ino].size = MEXE_HDR_WORDS + g_cc_len;
    return g_inodes[out_ino].size;
}

#endif
