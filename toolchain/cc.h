#ifndef MAYNIX_CC_H
#define MAYNIX_CC_H

#include "../include/maynix/hw.h"
#include "../include/maynix/syscall.h"
#include "../include/maynix/exec.h"
#include "../include/libc/string.h"
#include "../kernel/fs.h"
#include "../kernel/io.h"
#include "../kernel/syscall.h"

/* ============================================================================
 * MAYNIX Self-Hosting Optimizing C Compiler (`cc [-O0|-O2] <src.c> [-o <out>]`)
 *   Features:
 *     - `#define NAME VAL` object-like macros
 *     - Multi-function programs, parameters (up to 4), recursion
 *     - Global variables & 1D global arrays (`int g_arr[N];`, `g_arr[i]`)
 *     - Local variables, `if`/`else`, `while`, `for`, `break`, `continue`, `return`
 *     - Operators: + - * / % & | ^ << >> == != < <= > >= && || ! unary- += -= *= ++ --
 *     - String literals embedded in MEXE data tail
 *     - Kernel syscalls: puts, putint, putc, getc, getpid, ticks, sync,
 *                        peek, poke, bank_alloc, bank_free, bank_map, syscall
 *     - On-chip `-O2` optimizer: constant folding, algebraic identities,
 *       power-of-2 strength reduction, direct-immediate ALU operands (no push/pop!)
 *     - Links all MEXE binaries to fixed LRAM g_exec_buf[] for 1-cycle execution
 *       and slot-independent disk persistence!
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
int  g_cc_opt;      /* 0 = -O0, 2 = -O2 */
int  g_cc_base_addr;/* runtime LRAM load address = (int)g_exec_buf */

/* Macros (#define NAME VAL) */
#define CC_MAX_MACROS 16
char g_cc_mnames[256]; /* 16 * 16 */
int  g_cc_mvals[CC_MAX_MACROS];
int  g_cc_nmacros;

/* Functions */
#define CC_MAX_FUNCS 12
char g_cc_fnames[192]; /* 12 * 16 */
int  g_cc_foffs[CC_MAX_FUNCS];
int  g_cc_fnparams[CC_MAX_FUNCS];
int  g_cc_nfuncs;

/* Forward/recursive call patch table */
#define CC_MAX_PATCHES 32
int  g_cc_cpatch_slot[CC_MAX_PATCHES];
char g_cc_cpatch_name[512]; /* 32 * 16 */
int  g_cc_ncpatches;

/* Globals & global arrays */
#define CC_MAX_GLOBALS 16
char g_cc_gnames[256]; /* 16 * 16 */
int  g_cc_gsizes[CC_MAX_GLOBALS];
int  g_cc_goffs[CC_MAX_GLOBALS];
int  g_cc_nglobals;
int  g_cc_gpatch_slot[CC_MAX_PATCHES];
int  g_cc_gpatch_idx[CC_MAX_PATCHES];
int  g_cc_ngpatches;

/* String pool */
#define CC_MAX_STRS 12
#define CC_STR_POOL 160
char g_cc_str_pool[CC_STR_POOL];
int  g_cc_str_len;
int  g_cc_str_patch[CC_MAX_STRS];
int  g_cc_str_off[CC_MAX_STRS];
int  g_cc_nstrs;

/* Local & param symbols for current function (offset > 0 = param, < 0 = local) */
#define CC_MAX_LOCALS 16
char g_cc_lvars[256];
int  g_cc_loffs[CC_MAX_LOCALS];
int  g_cc_nvars;
int  g_cc_nlocals;

/* Loop break/continue patch stack */
int g_cc_brk_slots[16];
int g_cc_nbrk;
int g_cc_cont_target;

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

static void cc_imm_reg(int r, int v) {
    if (v >= -2048 && v <= 2047) cc_swi1(0, 0, 0, r, v);
    else                         cc_swi0(0, 0, 0, r, v);
}

static void cc_imm_ra(int v) { cc_imm_reg(MX_RA, v); }

static void cc_emit_syscall_call(void) {
    cc_swi0(0, 0, 1, MX_IP, MAYNIX_ABI_SYS_ADDR);
    cc_swi1(0, MX_REL_SP, 0, MX_SP, 4);
}

/* ---- Lexer ---- */
enum MxTok {
    MT_EOF = 0, MT_ID, MT_NUM, MT_STR,
    MT_INT, MT_IF, MT_ELSE, MT_WHILE, MT_FOR, MT_BREAK, MT_CONTINUE, MT_RETURN,
    MT_LPAREN, MT_RPAREN, MT_LBRACE, MT_RBRACE, MT_LBRACK, MT_RBRACK,
    MT_SEMI, MT_COMMA,
    MT_ASSIGN, MT_PLUSEQ, MT_MINUSEQ, MT_STAREQ, MT_INC, MT_DEC,
    MT_PLUS, MT_MINUS, MT_STAR, MT_SLASH, MT_MOD,
    MT_AMP, MT_PIPE, MT_CARET, MT_SHL, MT_SHR, MT_LAND, MT_LOR,
    MT_EQ, MT_NE, MT_LT, MT_LE, MT_GT, MT_GE, MT_BANG
};

const char *g_cc_src;
int  g_cc_pos;
int  g_cc_tok;
int  g_cc_val;
char g_cc_ident[24];
char g_cc_strbuf[64];

static int cc_find_macro(const char *nm) {
    int i;
    for (i = 0; i < g_cc_nmacros; i++) {
        if (k_strcmp(&g_cc_mnames[i * 16], nm) == 0) return i;
    }
    return -1;
}

static void cc_next(void) {
    while (g_cc_src[g_cc_pos]) {
        char c = g_cc_src[g_cc_pos];
        if (k_isspace(c)) { g_cc_pos++; continue; }
        if (c == '/' && g_cc_src[g_cc_pos + 1] == '/') {
            while (g_cc_src[g_cc_pos] && g_cc_src[g_cc_pos] != '\n') g_cc_pos++;
            continue;
        }
        if (c == '#') {
            g_cc_pos++;
            while (g_cc_src[g_cc_pos] == ' ' || g_cc_src[g_cc_pos] == '\t') g_cc_pos++;
            if (k_strncmp(g_cc_src + g_cc_pos, "define", 6) == 0) {
                g_cc_pos += 6;
                while (g_cc_src[g_cc_pos] == ' ' || g_cc_src[g_cc_pos] == '\t') g_cc_pos++;
                char mn[16];
                int n = 0;
                while (k_isalnum(g_cc_src[g_cc_pos]) && n < 15) mn[n++] = g_cc_src[g_cc_pos++];
                mn[n] = 0;
                while (g_cc_src[g_cc_pos] == ' ' || g_cc_src[g_cc_pos] == '\t') g_cc_pos++;
                int sign = 1;
                if (g_cc_src[g_cc_pos] == '-') { sign = -1; g_cc_pos++; }
                int mv = 0;
                while (k_isdigit(g_cc_src[g_cc_pos])) {
                    mv = mv * 10 + (g_cc_src[g_cc_pos++] - '0');
                }
                if (g_cc_nmacros < CC_MAX_MACROS) {
                    k_strncpy(&g_cc_mnames[g_cc_nmacros * 16], mn, 16);
                    g_cc_mvals[g_cc_nmacros] = mv * sign;
                    g_cc_nmacros++;
                }
            }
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
            v = v * 10 + (g_cc_src[g_cc_pos++] - '0');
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
        int mi = cc_find_macro(g_cc_ident);
        if (mi >= 0) { g_cc_val = g_cc_mvals[mi]; g_cc_tok = MT_NUM; return; }
        if (k_strcmp(g_cc_ident, "int") == 0)           g_cc_tok = MT_INT;
        else if (k_strcmp(g_cc_ident, "if") == 0)       g_cc_tok = MT_IF;
        else if (k_strcmp(g_cc_ident, "else") == 0)     g_cc_tok = MT_ELSE;
        else if (k_strcmp(g_cc_ident, "while") == 0)    g_cc_tok = MT_WHILE;
        else if (k_strcmp(g_cc_ident, "for") == 0)      g_cc_tok = MT_FOR;
        else if (k_strcmp(g_cc_ident, "break") == 0)    g_cc_tok = MT_BREAK;
        else if (k_strcmp(g_cc_ident, "continue") == 0) g_cc_tok = MT_CONTINUE;
        else if (k_strcmp(g_cc_ident, "return") == 0)   g_cc_tok = MT_RETURN;
        else g_cc_tok = MT_ID;
        return;
    }
    char c2 = g_cc_src[g_cc_pos + 1];
    if (c == '=' && c2 == '=') { g_cc_pos += 2; g_cc_tok = MT_EQ;      return; }
    if (c == '!' && c2 == '=') { g_cc_pos += 2; g_cc_tok = MT_NE;      return; }
    if (c == '<' && c2 == '=') { g_cc_pos += 2; g_cc_tok = MT_LE;      return; }
    if (c == '>' && c2 == '=') { g_cc_pos += 2; g_cc_tok = MT_GE;      return; }
    if (c == '<' && c2 == '<') { g_cc_pos += 2; g_cc_tok = MT_SHL;     return; }
    if (c == '>' && c2 == '>') { g_cc_pos += 2; g_cc_tok = MT_SHR;     return; }
    if (c == '&' && c2 == '&') { g_cc_pos += 2; g_cc_tok = MT_LAND;    return; }
    if (c == '|' && c2 == '|') { g_cc_pos += 2; g_cc_tok = MT_LOR;     return; }
    if (c == '+' && c2 == '=') { g_cc_pos += 2; g_cc_tok = MT_PLUSEQ;  return; }
    if (c == '-' && c2 == '=') { g_cc_pos += 2; g_cc_tok = MT_MINUSEQ; return; }
    if (c == '*' && c2 == '=') { g_cc_pos += 2; g_cc_tok = MT_STAREQ;  return; }
    if (c == '+' && c2 == '+') { g_cc_pos += 2; g_cc_tok = MT_INC;     return; }
    if (c == '-' && c2 == '-') { g_cc_pos += 2; g_cc_tok = MT_DEC;     return; }
    g_cc_pos++;
    if (c == '(') g_cc_tok = MT_LPAREN;
    else if (c == ')') g_cc_tok = MT_RPAREN;
    else if (c == '{') g_cc_tok = MT_LBRACE;
    else if (c == '}') g_cc_tok = MT_RBRACE;
    else if (c == '[') g_cc_tok = MT_LBRACK;
    else if (c == ']') g_cc_tok = MT_RBRACK;
    else if (c == ';') g_cc_tok = MT_SEMI;
    else if (c == ',') g_cc_tok = MT_COMMA;
    else if (c == '=') g_cc_tok = MT_ASSIGN;
    else if (c == '+') g_cc_tok = MT_PLUS;
    else if (c == '-') g_cc_tok = MT_MINUS;
    else if (c == '*') g_cc_tok = MT_STAR;
    else if (c == '/') g_cc_tok = MT_SLASH;
    else if (c == '%') g_cc_tok = MT_MOD;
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

static int cc_find_local(const char *nm) {
    int i;
    for (i = 0; i < g_cc_nvars; i++) {
        if (k_strcmp(&g_cc_lvars[i * 16], nm) == 0) return g_cc_loffs[i];
    }
    return 0; /* 0 = not found (valid offsets are >= 2 or <= -1) */
}

static int cc_add_local(const char *nm, int off) {
    if (g_cc_nvars >= CC_MAX_LOCALS) { g_cc_err = 1; return -1; }
    k_strncpy(&g_cc_lvars[g_cc_nvars * 16], nm, 16);
    g_cc_loffs[g_cc_nvars] = off;
    g_cc_nvars++;
    return off;
}

static int cc_find_global(const char *nm) {
    int i;
    for (i = 0; i < g_cc_nglobals; i++) {
        if (k_strcmp(&g_cc_gnames[i * 16], nm) == 0) return i;
    }
    return -1;
}

static void cc_emit_global_addr(int gidx, int reg) {
    int slot = cc_swi0(0, 0, 0, reg, 0);
    if (g_cc_ngpatches < CC_MAX_PATCHES) {
        g_cc_gpatch_slot[g_cc_ngpatches] = slot;
        g_cc_gpatch_idx[g_cc_ngpatches] = gidx;
        g_cc_ngpatches++;
    } else {
        g_cc_err = 1;
    }
}

/* Optimizer helper: power-of-2 check -> returns shift amount or -1 */
static int cc_pow2(int v) {
    if (v == 2) return 1;
    if (v == 4) return 2;
    if (v == 8) return 3;
    if (v == 16) return 4;
    if (v == 32) return 5;
    if (v == 64) return 6;
    return -1;
}

/* Expression parser with on-chip -O2 constant folding!
 * Sets (*is_c, *cval). If *is_c == 1, NO code was emitted yet!
 * Call cc_materialize(is_c, cval) to load constant into RA when needed. */
static void cc_materialize(int is_c, int cval) {
    if (is_c) cc_imm_ra(cval);
}

static void cc_expr_c(int *is_c, int *cval);

static void cc_expr(void) {
    int ic = 0, cv = 0;
    cc_expr_c(&ic, &cv);
    cc_materialize(ic, cv);
}

static void cc_emit_sys(int sysno, int nargs) {
    cc_expect(MT_LPAREN);
    int a_pushed = 0;
    /* Evaluate args into temp stack? Push sysno first, then args, then pad to 4! */
    cc_imm_ra(sysno); cc_push_ra();
    int i;
    for (i = 0; i < nargs; i++) {
        if (i > 0) cc_expect(MT_COMMA);
        cc_expr();
        cc_push_ra();
        a_pushed++;
    }
    cc_expect(MT_RPAREN);
    while (a_pushed < 3) {
        cc_imm_ra(0); cc_push_ra();
        a_pushed++;
    }
    cc_emit_syscall_call();
}

static void cc_primary_c(int *is_c, int *cval) {
    *is_c = 0; *cval = 0;
    if (g_cc_tok == MT_NUM) {
        if (g_cc_opt >= 2) { *is_c = 1; *cval = g_cc_val; }
        else cc_imm_ra(g_cc_val);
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
        } else g_cc_err = 1;
        cc_next();
        return;
    }
    if (g_cc_tok == MT_LPAREN) {
        cc_next();
        cc_expr_c(is_c, cval);
        cc_expect(MT_RPAREN);
        return;
    }
    if (g_cc_tok == MT_MINUS) {
        cc_next();
        int ic = 0, cv = 0;
        cc_primary_c(&ic, &cv);
        if (ic) { *is_c = 1; *cval = -cv; return; }
        cc_swi1(0, 0, 0, 16, 0);
        cc_swi1(0, 0, 1, 17, MX_RA);
        cc_swi1(0, 0, 1, MX_RA, 21);
        return;
    }
    if (g_cc_tok == MT_BANG) {
        cc_next();
        int ic = 0, cv = 0;
        cc_primary_c(&ic, &cv);
        if (ic) { *is_c = 1; *cval = !cv; return; }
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
            if (k_strcmp(nm, "puts") == 0)       { cc_emit_sys(SYS_PUTS, 1); return; }
            if (k_strcmp(nm, "putint") == 0)     { cc_emit_sys(SYS_PUTINT, 1); return; }
            if (k_strcmp(nm, "putc") == 0)       { cc_emit_sys(SYS_PUTC, 1); return; }
            if (k_strcmp(nm, "getc") == 0)       { cc_emit_sys(SYS_GETC, 0); return; }
            if (k_strcmp(nm, "getpid") == 0)     { cc_emit_sys(SYS_GETPID, 0); return; }
            if (k_strcmp(nm, "ticks") == 0)      { cc_emit_sys(SYS_TICKS, 0); return; }
            if (k_strcmp(nm, "sync") == 0)       { cc_emit_sys(SYS_SYNC, 0); return; }
            if (k_strcmp(nm, "bank_alloc") == 0) { cc_emit_sys(SYS_BANK_ALLOC, 0); return; }
            if (k_strcmp(nm, "bank_free") == 0)  { cc_emit_sys(SYS_BANK_FREE, 1); return; }
            if (k_strcmp(nm, "bank_map") == 0)   { cc_emit_sys(SYS_BANK_MAP, 2); return; }
            if (k_strcmp(nm, "peek") == 0) {
                cc_expect(MT_LPAREN); cc_expr(); cc_expect(MT_RPAREN);
                cc_swi1(0, MX_REL_RA, 1, MX_RA, 0);
                return;
            }
            if (k_strcmp(nm, "poke") == 0) {
                cc_expect(MT_LPAREN); cc_expr(); cc_push_ra(); cc_expect(MT_COMMA);
                cc_expr(); cc_expect(MT_RPAREN);
                cc_pop_reg(MX_RB);
                cc_swi1(MX_REL_RB, 0, 1, 0, MX_RA);
                return;
            }
            if (k_strcmp(nm, "syscall") == 0) {
                cc_expect(MT_LPAREN);
                cc_expr(); cc_push_ra(); cc_expect(MT_COMMA);
                cc_expr(); cc_push_ra(); cc_expect(MT_COMMA);
                cc_expr(); cc_push_ra(); cc_expect(MT_COMMA);
                cc_expr(); cc_push_ra(); cc_expect(MT_RPAREN);
                cc_emit_syscall_call();
                return;
            }
            /* User-defined function call! */
            cc_expect(MT_LPAREN);
            int nargs = 0;
            if (g_cc_tok != MT_RPAREN) {
                while (1) {
                    cc_expr();
                    cc_push_ra();
                    nargs++;
                    if (g_cc_tok == MT_COMMA) cc_next();
                    else break;
                }
            }
            cc_expect(MT_RPAREN);
            int pslot = cc_swi0(0, 0, 0, MX_IP, 0);
            if (g_cc_ncpatches < CC_MAX_PATCHES) {
                g_cc_cpatch_slot[g_cc_ncpatches] = pslot;
                k_strncpy(&g_cc_cpatch_name[g_cc_ncpatches * 16], nm, 16);
                g_cc_ncpatches++;
            } else g_cc_err = 1;
            if (nargs > 0) cc_swi1(0, MX_REL_SP, 0, MX_SP, nargs);
            return;
        }
        int loff = cc_find_local(nm);
        if (loff != 0) {
            cc_swi1(0, MX_REL_FP, 1, MX_RA, loff);
            return;
        }
        int gi = cc_find_global(nm);
        if (gi >= 0) {
            if (g_cc_tok == MT_LBRACK) {
                cc_next();
                cc_expr();
                cc_expect(MT_RBRACK);
                cc_emit_global_addr(gi, MX_RB);
                cc_swi1(0, 0, 1, 16, MX_RB);
                cc_swi1(0, 0, 1, 17, MX_RA);
                cc_swi1(0, 0, 1, MX_RA, 20);
                cc_swi1(0, MX_REL_RA, 1, MX_RA, 0);
            } else {
                cc_emit_global_addr(gi, MX_RA);
                cc_swi1(0, MX_REL_RA, 1, MX_RA, 0);
            }
            return;
        }
        g_cc_err = 1;
        return;
    }
    g_cc_err = 1;
}

static void cc_emit_alu_imm_or_pop(int alu_addr, int rhs_const, int rhs_val) {
    if (rhs_const) {
        cc_swi1(0, 0, 1, 16, MX_RA);
        cc_imm_reg(17, rhs_val);
        cc_swi1(0, 0, 1, MX_RA, alu_addr);
    } else {
        cc_pop_reg(MX_RB);
        cc_swi1(0, 0, 1, 16, MX_RB);
        cc_swi1(0, 0, 1, 17, MX_RA);
        cc_swi1(0, 0, 1, MX_RA, alu_addr);
    }
}

static void cc_mul_c(int *is_c, int *cval) {
    cc_primary_c(is_c, cval);
    while (g_cc_tok == MT_STAR || g_cc_tok == MT_SLASH || g_cc_tok == MT_MOD) {
        int op = g_cc_tok;
        cc_next();
        if (*is_c) {
            int rc = 0, rv = 0;
            cc_primary_c(&rc, &rv);
            if (rc) {
                if (op == MT_STAR) *cval = (*cval) * rv;
                else if (op == MT_SLASH && rv != 0) *cval = (*cval) / rv;
                else if (op == MT_MOD && rv != 0) *cval = (*cval) % rv;
                continue;
            }
            /* LHS was const, RHS is in RA -> emit! */
            if (op == MT_STAR) {
                if (*cval == 0) { cc_imm_ra(0); *is_c = 0; continue; }
                if (*cval == 1) { *is_c = 0; continue; }
                int sh = (g_cc_opt >= 2) ? cc_pow2(*cval) : -1;
                if (sh > 0) { cc_emit_alu_imm_or_pop(26, 1, sh); *is_c = 0; continue; }
                cc_emit_alu_imm_or_pop(22, 1, *cval);
                *is_c = 0;
                continue;
            }
            cc_swi1(0, 0, 1, MX_RB, MX_RA);
            cc_imm_ra(op == MT_SLASH ? SYS_SDIV : SYS_SMOD); cc_push_ra();
            cc_imm_ra(*cval); cc_push_ra();
            cc_swi1(0, 0, 1, MX_RA, MX_RB); cc_push_ra();
            cc_imm_ra(0); cc_push_ra();
            cc_emit_syscall_call();
            *is_c = 0;
            continue;
        }
        /* LHS already in RA */
        if (g_cc_opt >= 2 && op == MT_STAR && g_cc_tok == MT_NUM) {
            int rv = g_cc_val; cc_next();
            if (rv == 0) cc_imm_ra(0);
            else if (rv == 1) {}
            else {
                int sh = cc_pow2(rv);
                if (sh > 0) cc_emit_alu_imm_or_pop(26, 1, sh);
                else cc_emit_alu_imm_or_pop(22, 1, rv);
            }
            continue;
        }
        cc_push_ra();
        int rc = 0, rv = 0;
        cc_primary_c(&rc, &rv);
        cc_materialize(rc, rv);
        if (op == MT_STAR) {
            cc_emit_alu_imm_or_pop(22, 0, 0);
        } else {
            cc_pop_reg(MX_RB); /* RB=lhs, RA=rhs */
            cc_swi1(0, 0, 1, MX_RC, MX_RA);
            cc_imm_ra(op == MT_SLASH ? SYS_SDIV : SYS_SMOD); cc_push_ra();
            cc_swi1(0, 0, 1, MX_RA, MX_RB); cc_push_ra();
            cc_swi1(0, 0, 1, MX_RA, MX_RC); cc_push_ra();
            cc_imm_ra(0); cc_push_ra();
            cc_emit_syscall_call();
        }
    }
}

static void cc_add_c(int *is_c, int *cval) {
    cc_mul_c(is_c, cval);
    while (g_cc_tok == MT_PLUS || g_cc_tok == MT_MINUS) {
        int op = g_cc_tok;
        int alu = (op == MT_PLUS) ? 20 : 21;
        cc_next();
        if (*is_c) {
            int rc = 0, rv = 0;
            cc_mul_c(&rc, &rv);
            if (rc) {
                *cval = (op == MT_PLUS) ? (*cval + rv) : (*cval - rv);
                continue;
            }
            /* LHS const, RHS in RA */
            if (op == MT_PLUS && *cval == 0) { *is_c = 0; continue; }
            cc_imm_reg(16, *cval);
            cc_swi1(0, 0, 1, 17, MX_RA);
            cc_swi1(0, 0, 1, MX_RA, alu);
            *is_c = 0;
            continue;
        }
        if (g_cc_opt >= 2 && g_cc_tok == MT_NUM) {
            int saved = g_cc_pos;
            int rv = g_cc_val;
            cc_next();
            if (g_cc_tok != MT_STAR && g_cc_tok != MT_SLASH && g_cc_tok != MT_MOD) {
                if (rv != 0) cc_emit_alu_imm_or_pop(alu, 1, rv);
                continue;
            }
            /* Backtrack if higher-precedence mul/div follows */
            g_cc_pos = saved;
            g_cc_tok = MT_NUM;
            g_cc_val = rv;
        }
        cc_push_ra();
        int rc = 0, rv = 0;
        cc_mul_c(&rc, &rv);
        if (rc) {
            cc_pop_reg(MX_RA);
            if (rv != 0) cc_emit_alu_imm_or_pop(alu, 1, rv);
        } else {
            cc_emit_alu_imm_or_pop(alu, 0, 0);
        }
    }
}

static void cc_shift_c(int *is_c, int *cval) {
    cc_add_c(is_c, cval);
    while (g_cc_tok == MT_SHL || g_cc_tok == MT_SHR) {
        int op = g_cc_tok;
        int alu = (op == MT_SHL) ? 26 : 28;
        cc_next();
        if (*is_c) {
            int rc = 0, rv = 0;
            cc_add_c(&rc, &rv);
            if (rc) {
                *cval = (op == MT_SHL) ? (*cval << rv) : (*cval >> rv);
                continue;
            }
            cc_imm_reg(16, *cval);
            cc_swi1(0, 0, 1, 17, MX_RA);
            cc_swi1(0, 0, 1, MX_RA, alu);
            *is_c = 0;
            continue;
        }
        cc_push_ra();
        int rc = 0, rv = 0;
        cc_add_c(&rc, &rv);
        if (rc) { cc_pop_reg(MX_RA); cc_emit_alu_imm_or_pop(alu, 1, rv); }
        else cc_emit_alu_imm_or_pop(alu, 0, 0);
    }
}

static void cc_rel_c(int *is_c, int *cval) {
    cc_shift_c(is_c, cval);
    while (g_cc_tok == MT_LT || g_cc_tok == MT_LE || g_cc_tok == MT_GT || g_cc_tok == MT_GE ||
           g_cc_tok == MT_EQ || g_cc_tok == MT_NE) {
        int t = g_cc_tok;
        cc_next();
        cc_materialize(*is_c, *cval);
        *is_c = 0;
        /* Fast direct-immediate comparison in -O2! */
        if (g_cc_opt >= 2 && g_cc_tok == MT_NUM && (t == MT_LT || t == MT_EQ)) {
            int rv = g_cc_val; cc_next();
            cc_emit_alu_imm_or_pop(t == MT_EQ ? 29 : 30, 1, rv);
            continue;
        }
        cc_push_ra();
        int rc = 0, rv = 0;
        cc_shift_c(&rc, &rv);
        cc_materialize(rc, rv);
        if (t == MT_EQ)      cc_emit_alu_imm_or_pop(29, 0, 0);
        else if (t == MT_LT) cc_emit_alu_imm_or_pop(30, 0, 0);
        else if (t == MT_NE) {
            cc_emit_alu_imm_or_pop(29, 0, 0);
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
            cc_emit_alu_imm_or_pop(30, 0, 0);
            cc_swi1(0, 0, 1, 16, MX_RA);
            cc_swi1(0, 0, 0, 17, 0);
            cc_swi1(0, 0, 1, MX_RA, 29);
        }
    }
}

static void cc_bit_c(int *is_c, int *cval) {
    cc_rel_c(is_c, cval);
    while (g_cc_tok == MT_AMP || g_cc_tok == MT_PIPE || g_cc_tok == MT_CARET ||
           g_cc_tok == MT_LAND || g_cc_tok == MT_LOR) {
        int op = g_cc_tok;
        cc_next();
        cc_materialize(*is_c, *cval);
        *is_c = 0;
        cc_push_ra();
        int rc = 0, rv = 0;
        cc_rel_c(&rc, &rv);
        cc_materialize(rc, rv);
        int alu = (op == MT_AMP || op == MT_LAND) ? 23 : ((op == MT_PIPE || op == MT_LOR) ? 24 : 25);
        cc_emit_alu_imm_or_pop(alu, 0, 0);
    }
}

static void cc_expr_c(int *is_c, int *cval) { cc_bit_c(is_c, cval); }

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

/* Parse assignment/inc/dec/call starting with identifier `nm` */
static void cc_parse_id_stmt(const char *nm, int expect_semi) {
    int loff = cc_find_local(nm);
    int gi   = (loff == 0) ? cc_find_global(nm) : -1;

    if (loff != 0 && (g_cc_tok == MT_ASSIGN || g_cc_tok == MT_PLUSEQ ||
                      g_cc_tok == MT_MINUSEQ || g_cc_tok == MT_STAREQ ||
                      g_cc_tok == MT_INC || g_cc_tok == MT_DEC)) {
        int op = g_cc_tok;
        cc_next();
        if (op == MT_INC || op == MT_DEC) {
            cc_swi1(0, MX_REL_FP, 1, 16, loff);
            cc_swi1(0, 0, 0, 17, 1);
            cc_swi1(MX_REL_FP, 0, 1, loff, op == MT_INC ? 20 : 21);
        } else if (op == MT_ASSIGN) {
            cc_expr();
            cc_swi1(MX_REL_FP, 0, 1, loff, MX_RA);
        } else {
            cc_expr();
            cc_swi1(0, MX_REL_FP, 1, 16, loff);
            cc_swi1(0, 0, 1, 17, MX_RA);
            int alu = (op == MT_PLUSEQ) ? 20 : (op == MT_MINUSEQ ? 21 : 22);
            cc_swi1(MX_REL_FP, 0, 1, loff, alu);
        }
        if (expect_semi) cc_expect(MT_SEMI);
        return;
    }
    if (gi >= 0 && g_cc_tok == MT_LBRACK) {
        cc_next();
        cc_expr();
        cc_expect(MT_RBRACK);
        cc_emit_global_addr(gi, MX_RB);
        cc_swi1(0, 0, 1, 16, MX_RB);
        cc_swi1(0, 0, 1, 17, MX_RA);
        cc_swi1(0, 0, 1, MX_RA, 20);
        cc_push_ra(); /* save element address */
        int op = g_cc_tok;
        cc_expect(MT_ASSIGN);
        cc_expr();
        cc_pop_reg(MX_RB);
        cc_swi1(MX_REL_RB, 0, 1, 0, MX_RA);
        (void)op;
        if (expect_semi) cc_expect(MT_SEMI);
        return;
    }
    if (gi >= 0 && g_cc_tok == MT_ASSIGN) {
        cc_next();
        cc_expr();
        cc_emit_global_addr(gi, MX_RB);
        cc_swi1(MX_REL_RB, 0, 1, 0, MX_RA);
        if (expect_semi) cc_expect(MT_SEMI);
        return;
    }
    /* Otherwise expression statement (function call) */
    g_cc_err = 1;
}

static void cc_stmt(void) {
    if (g_cc_tok == MT_LBRACE) { cc_block(); return; }
    if (g_cc_tok == MT_SEMI)   { cc_next(); return; }
    if (g_cc_tok == MT_INT) {
        cc_next();
        if (g_cc_tok != MT_ID) { g_cc_err = 1; return; }
        g_cc_nlocals++;
        int off = cc_add_local(g_cc_ident, -g_cc_nlocals);
        cc_next();
        if (g_cc_tok == MT_ASSIGN) {
            cc_next();
            cc_expr();
            cc_swi1(MX_REL_FP, 0, 1, off, MX_RA);
        } else {
            cc_swi1(MX_REL_FP, 0, 0, off, 0);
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
    if (g_cc_tok == MT_BREAK) {
        cc_next(); cc_expect(MT_SEMI);
        int slot = cc_swi0(0, 0, 0, MX_IP, 0);
        if (g_cc_nbrk < 16) g_cc_brk_slots[g_cc_nbrk++] = slot;
        return;
    }
    if (g_cc_tok == MT_CONTINUE) {
        cc_next(); cc_expect(MT_SEMI);
        cc_swi0(0, 0, 0, MX_IP, g_cc_cont_target);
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
        g_cc_out[patch_t] = g_cc_base_addr + g_cc_len;
        cc_stmt();
        if (g_cc_tok == MT_ELSE) {
            int patch_end = cc_swi0(0, 0, 0, MX_IP, 0);
            g_cc_out[patch_f] = g_cc_base_addr + g_cc_len;
            cc_next();
            cc_stmt();
            g_cc_out[patch_end] = g_cc_base_addr + g_cc_len;
        } else {
            g_cc_out[patch_f] = g_cc_base_addr + g_cc_len;
        }
        return;
    }
    if (g_cc_tok == MT_WHILE) {
        cc_next();
        int saved_brk = g_cc_nbrk;
        int saved_cont = g_cc_cont_target;
        int loop_addr = g_cc_base_addr + g_cc_len;
        g_cc_cont_target = loop_addr;
        cc_expect(MT_LPAREN);
        cc_expr();
        cc_expect(MT_RPAREN);
        cc_swi1(0, 0, 1, MX_RC, MX_RA);
        int patch_body = cc_swi0(0, 0, 0, MX_RA, 0);
        int patch_exit = cc_swi0(0, 0, 0, MX_RB, 0);
        cc_swi1(0, 0, 1, MX_IP, MX_SW);
        g_cc_out[patch_body] = g_cc_base_addr + g_cc_len;
        cc_stmt();
        cc_swi0(0, 0, 0, MX_IP, loop_addr);
        int exit_addr = g_cc_base_addr + g_cc_len;
        g_cc_out[patch_exit] = exit_addr;
        while (g_cc_nbrk > saved_brk) g_cc_out[g_cc_brk_slots[--g_cc_nbrk]] = exit_addr;
        g_cc_cont_target = saved_cont;
        return;
    }
    if (g_cc_tok == MT_FOR) {
        cc_next();
        cc_expect(MT_LPAREN);
        if (g_cc_tok != MT_SEMI) cc_stmt();
        else cc_next();
        int saved_brk = g_cc_nbrk;
        int saved_cont = g_cc_cont_target;
        int cond_addr = g_cc_base_addr + g_cc_len;
        if (g_cc_tok != MT_SEMI) cc_expr();
        else cc_imm_ra(1);
        cc_expect(MT_SEMI);
        cc_swi1(0, 0, 1, MX_RC, MX_RA);
        int patch_body = cc_swi0(0, 0, 0, MX_RA, 0);
        int patch_exit = cc_swi0(0, 0, 0, MX_RB, 0);
        cc_swi1(0, 0, 1, MX_IP, MX_SW);
        int step_addr = g_cc_base_addr + g_cc_len;
        g_cc_cont_target = step_addr;
        if (g_cc_tok != MT_RPAREN) {
            if (g_cc_tok == MT_ID) {
                char snm[24];
                k_strncpy(snm, g_cc_ident, 24);
                cc_next();
                cc_parse_id_stmt(snm, 0);
            } else cc_expr();
        }
        cc_expect(MT_RPAREN);
        cc_swi0(0, 0, 0, MX_IP, cond_addr);
        g_cc_out[patch_body] = g_cc_base_addr + g_cc_len;
        cc_stmt();
        cc_swi0(0, 0, 0, MX_IP, step_addr);
        int exit_addr = g_cc_base_addr + g_cc_len;
        g_cc_out[patch_exit] = exit_addr;
        while (g_cc_nbrk > saved_brk) g_cc_out[g_cc_brk_slots[--g_cc_nbrk]] = exit_addr;
        g_cc_cont_target = saved_cont;
        return;
    }
    if (g_cc_tok == MT_ID) {
        int saved_pos = g_cc_pos;
        char nm[24];
        k_strncpy(nm, g_cc_ident, 24);
        cc_next();
        if (g_cc_tok == MT_ASSIGN || g_cc_tok == MT_PLUSEQ || g_cc_tok == MT_MINUSEQ ||
            g_cc_tok == MT_STAREQ || g_cc_tok == MT_INC || g_cc_tok == MT_DEC ||
            g_cc_tok == MT_LBRACK) {
            cc_parse_id_stmt(nm, 1);
            return;
        }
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

static void cc_parse_top(void) {
    cc_expect(MT_INT);
    if (g_cc_tok != MT_ID) { g_cc_err = 1; return; }
    char nm[24];
    k_strncpy(nm, g_cc_ident, 24);
    cc_next();

    /* Global variable or global array */
    if (g_cc_tok == MT_SEMI || g_cc_tok == MT_LBRACK) {
        int gsz = 1;
        if (g_cc_tok == MT_LBRACK) {
            cc_next();
            if (g_cc_tok == MT_NUM) { gsz = g_cc_val; cc_next(); }
            cc_expect(MT_RBRACK);
        }
        cc_expect(MT_SEMI);
        if (g_cc_nglobals < CC_MAX_GLOBALS) {
            k_strncpy(&g_cc_gnames[g_cc_nglobals * 16], nm, 16);
            g_cc_gsizes[g_cc_nglobals] = gsz;
            g_cc_nglobals++;
        } else g_cc_err = 1;
        return;
    }

    /* Function definition */
    cc_expect(MT_LPAREN);
    char pnames[64]; /* 4 * 16 */
    int nparams = 0;
    if (g_cc_tok != MT_RPAREN) {
        while (1) {
            cc_expect(MT_INT);
            if (g_cc_tok == MT_ID && nparams < 4) {
                k_strncpy(&pnames[nparams * 16], g_cc_ident, 16);
                nparams++;
                cc_next();
            } else { g_cc_err = 1; break; }
            if (g_cc_tok == MT_COMMA) cc_next();
            else break;
        }
    }
    cc_expect(MT_RPAREN);

    if (g_cc_nfuncs < CC_MAX_FUNCS) {
        k_strncpy(&g_cc_fnames[g_cc_nfuncs * 16], nm, 16);
        g_cc_foffs[g_cc_nfuncs] = g_cc_len;
        g_cc_fnparams[g_cc_nfuncs] = nparams;
        g_cc_nfuncs++;
    } else { g_cc_err = 1; return; }

    g_cc_nvars = 0;
    g_cc_nlocals = 0;
    int p;
    for (p = 0; p < nparams; p++) {
        cc_add_local(&pnames[p * 16], 2 + (nparams - 1 - p));
    }

    /* Prologue */
    cc_swi1(0, MX_REL_SP, 0, MX_SP, -1);
    cc_swi1(MX_REL_SP, 0, 1, 0, MX_RP);
    cc_swi1(0, MX_REL_SP, 0, MX_SP, -1);
    cc_swi1(MX_REL_SP, 0, 1, 0, MX_FP);
    cc_swi1(0, 0, 1, MX_FP, MX_SP);
    int sp_patch_idx = g_cc_len;
    cc_swi1(0, MX_REL_SP, 0, MX_SP, 0); /* patched with -g_cc_nlocals */

    cc_block();

    /* Patch local frame reservation */
    if (g_cc_nlocals > 0) {
        int saved_len = g_cc_len;
        g_cc_len = sp_patch_idx;
        cc_swi1(0, MX_REL_SP, 0, MX_SP, -g_cc_nlocals);
        g_cc_len = saved_len;
    }

    cc_imm_ra(0);
    cc_emit_epilogue();
}

static int maynix_cc_compile(const char *src_text, int out_ino, int opt_lvl) {
    /* Compile into LRAM g_exec_buf first, then copy into banked MFS slot! */
    g_cc_out       = g_exec_buf;
    g_cc_cap       = MEXE_MAX_WORDS;
    g_cc_len       = 0;
    g_cc_err       = 0;
    g_cc_opt       = opt_lvl;
    g_cc_is64      = hw_is_64bit();
    g_cc_base_addr = (int)g_exec_buf;
    g_cc_nmacros   = 0;
    g_cc_nfuncs    = 0;
    g_cc_ncpatches = 0;
    g_cc_nglobals  = 0;
    g_cc_ngpatches = 0;
    g_cc_nstrs     = 0;
    g_cc_str_len   = 0;
    g_cc_nbrk      = 0;
    g_cc_src       = src_text;
    g_cc_pos       = 0;

    cc_next();
    while (g_cc_tok != MT_EOF && !g_cc_err) {
        cc_parse_top();
    }

    /* Resolve function call patches */
    int i, j;
    int main_off = -1;
    for (i = 0; i < g_cc_nfuncs; i++) {
        if (k_strcmp(&g_cc_fnames[i * 16], "main") == 0) main_off = g_cc_foffs[i];
    }
    if (main_off < 0) g_cc_err = 1;

    for (i = 0; i < g_cc_ncpatches; i++) {
        int found = -1;
        for (j = 0; j < g_cc_nfuncs; j++) {
            if (k_strcmp(&g_cc_cpatch_name[i * 16], &g_cc_fnames[j * 16]) == 0) {
                found = g_cc_foffs[j];
                break;
            }
        }
        if (found < 0) g_cc_err = 1;
        else g_cc_out[g_cc_cpatch_slot[i]] = g_cc_base_addr + found;
    }

    /* Append globals & patch global references */
    for (i = 0; i < g_cc_nglobals; i++) {
        g_cc_goffs[i] = g_cc_len;
        for (j = 0; j < g_cc_gsizes[i]; j++) cc_w(0);
    }
    for (i = 0; i < g_cc_ngpatches; i++) {
        g_cc_out[g_cc_gpatch_slot[i]] = g_cc_base_addr + g_cc_goffs[g_cc_gpatch_idx[i]];
    }

    /* Append string literals & patch string addresses */
    int str_base = g_cc_len;
    for (i = 0; i < g_cc_str_len; i++) cc_w(g_cc_str_pool[i]);
    for (i = 0; i < g_cc_nstrs; i++) {
        g_cc_out[g_cc_str_patch[i]] = g_cc_base_addr + str_base + g_cc_str_off[i];
    }

    if (g_cc_err) return -1;

    /* Write MEXE header + payload into banked MFS slot */
    int *img = mfs_slot_ptr(g_inodes[out_ino].slot);
    img[0] = MEXE_MAGIC;
    img[1] = g_cc_is64 ? 64 : 32;
    img[2] = main_off;
    img[3] = g_cc_len;
    for (i = 0; i < g_cc_len; i++) img[MEXE_HDR_WORDS + i] = g_cc_out[i];
    g_inodes[out_ino].size = MEXE_HDR_WORDS + g_cc_len;
    return g_inodes[out_ino].size;
}

#endif
