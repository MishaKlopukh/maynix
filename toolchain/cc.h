#ifndef MAYNIX_CC_H
#define MAYNIX_CC_H

#ifndef MAYNIX_HOST
#include "../include/maynix/hw.h"
#include "../include/maynix/syscall.h"
#include "../include/maynix/exec.h"
#include "../include/libc/string.h"
#include "../kernel/fs.h"
#include "../kernel/io.h"
#include "../kernel/syscall.h"
#define CC_WORD int
#define CC_ONE  1
#else
#include <stdint.h>
#include "../include/maynix/syscall.h"
#include "../include/maynix/exec.h"
#include "../include/libc/string.h"
#define CC_WORD int64_t
#define CC_ONE  ((int64_t)1)
#endif

/* ============================================================================
 * MAYNIX Self-Hosting Full-Featured Optimizing C Compiler (`cc`)
 *
 *   Preprocessor: #include "/path", #define NAME VAL, #ifdef/#ifndef/#else/#endif
 *   Types:        int, char, short, long, unsigned, signed, const, static, void,
 *                 pointers (*), 1D local & global arrays, struct, typedef, enum, sizeof
 *   Access:       *p, &x, a[i], s.field, p->field (rvalue & lvalue), casts (int)x
 *   Operators:    + - * / % << >> & | ^ ~ == != < <= > >= && || ! unary-
 *                 ?: ++ -- = += -= *= /= %= <<= >>= &= |= ^=
 *   Control:      if/else, while, do-while, for, switch/case/default, break,
 *                 continue, return
 *   Built-ins:    puts, putint, putc, getc, getpid, ticks, sync, peek, poke,
 *                 bank_alloc, bank_free, bank_map, call_addr, syscall
 *   Optimizer (-O2):
 *     - Constant folding (+ - * / % << >> & | ^ ~ ! == != < <= > >= ?:)
 *     - Algebraic identities (x+0, x-0, x*1, x*0, x|0, x^0, x<<0)
 *     - Strength reduction (x*2^k -> x<<k, x/2^k -> x>>k, x%2^k -> x&(2^k-1))
 *     - Dead-branch elimination (if(0), if(1), while(0))
 *     - Direct-immediate ALU operands (no stack push/pop for constants)
 *     - Peephole pass (eliminates redundant PUSH/POP and dead fallthrough JMP)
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

CC_WORD *g_cc_out;
int  g_cc_cap;
int  g_cc_len;
int  g_cc_is64;
int  g_cc_err;
int  g_cc_opt;
int  g_cc_base_addr;

/* Preprocessor & expanded source buffer (in SHRAM Bank 1 to save LRAM!) */
#define CC_PP_BASE    (SHRAM_BASE + 0x1000)
#define CC_PP_CAP     2048

#define CC_MAX_MACROS 24
char g_cc_mnames[384]; /* 24 * 16 */
int  g_cc_mvals[CC_MAX_MACROS];
int  g_cc_nmacros;

/* Struct definitions (up to 6 structs, 6 fields each) */
#define CC_MAX_STRUCTS 6
#define CC_MAX_FIELDS  6
char g_cc_snames[96];     /* 6 * 16 */
int  g_cc_snfields[CC_MAX_STRUCTS];
char g_cc_flds[576];      /* 6 * 6 * 16 */
int  g_cc_nstructs;

/* Functions */
#define CC_MAX_FUNCS 16
char g_cc_fnames[256]; /* 16 * 16 */
int  g_cc_foffs[CC_MAX_FUNCS];
int  g_cc_nfuncs;

/* Forward/recursive call & global patches */
#define CC_MAX_PATCHES 48
int  g_cc_cpatch_slot[CC_MAX_PATCHES];
char g_cc_cpatch_name[768]; /* 48 * 16 */
int  g_cc_ncpatches;

#define CC_MAX_GLOBALS 16
char g_cc_gnames[256];
int  g_cc_gsizes[CC_MAX_GLOBALS];
int  g_cc_gstype[CC_MAX_GLOBALS]; /* -1=scalar/arr, >=0=struct idx */
int  g_cc_goffs[CC_MAX_GLOBALS];
int  g_cc_nglobals;
int  g_cc_gpatch_slot[CC_MAX_PATCHES];
int  g_cc_gpatch_idx[CC_MAX_PATCHES];
int  g_cc_ngpatches;

/* Global initializers */
int  g_cc_ginit_off[CC_MAX_GLOBALS];
int  g_cc_ginit_cnt[CC_MAX_GLOBALS];
int  g_cc_ginits[64];
int  g_cc_nginits;

/* String pool */
#define CC_MAX_STRS 16
#define CC_STR_POOL 192
char g_cc_str_pool[CC_STR_POOL];
int  g_cc_str_len;
int  g_cc_str_patch[CC_MAX_STRS];
int  g_cc_str_off[CC_MAX_STRS];
int  g_cc_nstrs;

/* Local & param symbols for current function */
#define CC_MAX_LOCALS 20
char g_cc_lvars[320];  /* 20 * 16 */
int  g_cc_loffs[CC_MAX_LOCALS];
int  g_cc_lisarr[CC_MAX_LOCALS]; /* 1 if local array or struct (address = FP+off) */
int  g_cc_lstype[CC_MAX_LOCALS]; /* -1=scalar, >=0=struct idx */
int  g_cc_nvars;
int  g_cc_nlocals;

/* Loop / switch break & continue patch stack */
int g_cc_brk_slots[24];
int g_cc_nbrk;
int g_cc_cont_target;

static void cc_w(CC_WORD w) {
    if (g_cc_len < g_cc_cap) g_cc_out[g_cc_len++] = w;
    else g_cc_err = 1;
}

/* On-chip -O2 ALU Operand CSE tracker (invalidated at branch/call/label boundaries) */
CC_WORD g_cc_alua_w;
CC_WORD g_cc_alub_w;

static void cc_cse_reset(void) {
    g_cc_alua_w = 0;
    g_cc_alub_w = 0;
}

static void cc_swi1(int drs, int srs, int lit, int dst, int src) {
    /* -O2 Peephole: skip no-op self-moves (#r ~> r) and SP+0 ~> SP */
    if (g_cc_opt >= 2) {
        if (drs == 0 && srs == 0 && lit == 1 && dst == src && dst >= 1 && dst <= 6) return;
        if (drs == 0 && srs == MX_REL_SP && lit == 0 && dst == MX_SP && src == 0) return;
    }
    CC_WORD one = CC_ONE;
    CC_WORD w = 0;
    if (g_cc_is64) {
        CC_WORD m24 = (one << 24) - 1;
        CC_WORD m32 = ((one << 31) << 1) - 1;
        w = (one << 63) | ((CC_WORD)drs << 60) | ((CC_WORD)srs << 57) | ((CC_WORD)lit << 56) |
            (((CC_WORD)dst & m24) << 32) | ((CC_WORD)src & m32);
    } else {
        w = (one << 31) | ((CC_WORD)drs << 28) | ((CC_WORD)srs << 25) | ((CC_WORD)lit << 24) |
            (((CC_WORD)dst & 4095) << 12) | ((CC_WORD)src & 4095);
    }
    /* -O2 ALU Operand CSE: skip redundant identical ALU_A (16) / ALU_B (17) load */
    if (g_cc_opt >= 2 && drs == 0 && srs == 0) {
        if (dst == 16) {
            if (w == g_cc_alua_w && w != 0) return;
            g_cc_alua_w = w;
        } else if (dst == 17) {
            if (w == g_cc_alub_w && w != 0) return;
            g_cc_alub_w = w;
        } else {
            /* Writing a register invalidates cached ALU operand that read it */
            if (dst == MX_IP) cc_cse_reset();
            else { g_cc_alua_w = 0; g_cc_alub_w = 0; }
        }
    } else {
        cc_cse_reset();
    }
    cc_w(w);
}

static int cc_swi0(int drs, int srs, int lit, int dst, int src) {
    cc_cse_reset();
    CC_WORD one = CC_ONE;
    if (g_cc_is64) {
        CC_WORD m56 = (one << 56) - 1;
        CC_WORD w = ((CC_WORD)drs << 60) | ((CC_WORD)srs << 57) | ((CC_WORD)lit << 56) | ((CC_WORD)dst & m56);
        cc_w(w);
    } else {
        CC_WORD m24 = (one << 24) - 1;
        CC_WORD w = ((CC_WORD)drs << 28) | ((CC_WORD)srs << 25) | ((CC_WORD)lit << 24) | ((CC_WORD)dst & m24);
        cc_w(w);
    }
    int slot = g_cc_len;
    cc_w((CC_WORD)src);
    return slot;
}

static void cc_push_ra(void) {
    cc_swi1(0, MX_REL_SP, 0, MX_SP, -1);
    cc_swi1(MX_REL_SP, 0, 1, 0, MX_RA);
}

static void cc_pop_reg(int r) {
    /* Peephole: if previous 2 words were PUSH #RA and we're popping into RB/RA */
    if (g_cc_opt >= 2 && g_cc_len >= 2) {
        CC_WORD w_sp_dec = 0, w_st_ra = 0;
        CC_WORD one = CC_ONE;
        if (g_cc_is64) {
            CC_WORD m24 = (one << 24) - 1;
            CC_WORD m32 = ((one << 31) << 1) - 1;
            w_sp_dec = (one << 63) | ((CC_WORD)MX_REL_SP << 57) | (((CC_WORD)MX_SP & m24) << 32) | ((CC_WORD)(-1) & m32);
            w_st_ra  = (one << 63) | ((CC_WORD)MX_REL_SP << 60) | (one << 56) | ((CC_WORD)MX_RA & m32);
        } else {
            w_sp_dec = (one << 31) | ((CC_WORD)MX_REL_SP << 25) | (((CC_WORD)MX_SP & 4095) << 12) | ((CC_WORD)(-1) & 4095);
            w_st_ra  = (one << 31) | ((CC_WORD)MX_REL_SP << 28) | (one << 24) | ((CC_WORD)MX_RA & 4095);
        }
        if (g_cc_out[g_cc_len - 2] == w_sp_dec && g_cc_out[g_cc_len - 1] == w_st_ra) {
            g_cc_len -= 2;
            if (r != MX_RA) cc_swi1(0, 0, 1, r, MX_RA);
            return;
        }
    }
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

/* ---- Preprocessor (#include from MFS2, #define, #ifdef/#ifndef/#else/#endif) ---- */
static int cc_find_macro(const char *nm) {
    int i;
    for (i = 0; i < g_cc_nmacros; i++) {
        if (k_strcmp(&g_cc_mnames[i * 16], nm) == 0) return i;
    }
    return -1;
}

static void cc_add_macro(const char *nm, int val) {
    int ex = cc_find_macro(nm);
    if (ex >= 0) { g_cc_mvals[ex] = val; return; }
    if (g_cc_nmacros < CC_MAX_MACROS) {
        k_strncpy(&g_cc_mnames[g_cc_nmacros * 16], nm, 16);
        g_cc_mvals[g_cc_nmacros] = val;
        g_cc_nmacros++;
    }
}

int g_cc_pp_len;

static void cc_pp_emit_ch(int c) {
    if (g_cc_pp_len < CC_PP_CAP - 1) {
        poke(CC_PP_BASE + g_cc_pp_len, c);
        g_cc_pp_len++;
    }
}

static void cc_preprocess_str(const char *src, int depth) {
    if (depth > 4) return;
    int pos = 0;
    int skip_stack[8];
    int sp = 0;
    int skipping = 0;

    while (src[pos]) {
        /* Line start: check for '#' directive */
        int ls = pos;
        while (src[pos] == ' ' || src[pos] == '\t') pos++;
        if (src[pos] == '#') {
            pos++;
            while (src[pos] == ' ' || src[pos] == '\t') pos++;
            char dir[16];
            int dn = 0;
            while (k_isalpha(src[pos]) && dn < 15) dir[dn++] = src[pos++];
            dir[dn] = 0;
            while (src[pos] == ' ' || src[pos] == '\t') pos++;

            if (k_strcmp(dir, "ifdef") == 0 || k_strcmp(dir, "ifndef") == 0) {
                char mn[16];
                int n = 0;
                while (k_isalnum(src[pos]) && n < 15) mn[n++] = src[pos++];
                mn[n] = 0;
                int defd = (cc_find_macro(mn) >= 0);
                int cond = (dir[2] == 'n') ? !defd : defd;
                if (sp < 8) skip_stack[sp++] = skipping;
                if (!cond) skipping = 1;
            } else if (k_strcmp(dir, "else") == 0) {
                int parent_skip = (sp > 0) ? skip_stack[sp - 1] : 0;
                if (!parent_skip) skipping = !skipping;
            } else if (k_strcmp(dir, "endif") == 0) {
                if (sp > 0) skipping = skip_stack[--sp];
                else skipping = 0;
            } else if (!skipping && k_strcmp(dir, "define") == 0) {
                char mn[16];
                int n = 0;
                while (k_isalnum(src[pos]) && n < 15) mn[n++] = src[pos++];
                mn[n] = 0;
                while (src[pos] == ' ' || src[pos] == '\t') pos++;
                int sign = 1;
                if (src[pos] == '-') { sign = -1; pos++; }
                int mv = 0;
                if (src[pos] == '0' && (src[pos + 1] == 'x' || src[pos + 1] == 'X')) {
                    pos += 2;
                    while (1) {
                        char hc = src[pos];
                        if (hc >= '0' && hc <= '9') mv = mv * 16 + (hc - '0');
                        else if (hc >= 'a' && hc <= 'f') mv = mv * 16 + (hc - 'a' + 10);
                        else if (hc >= 'A' && hc <= 'F') mv = mv * 16 + (hc - 'A' + 10);
                        else break;
                        pos++;
                    }
                } else {
                    while (k_isdigit(src[pos])) mv = mv * 10 + (src[pos++] - '0');
                }
                cc_add_macro(mn, mv * sign);
            } else if (!skipping && k_strcmp(dir, "include") == 0) {
                if (src[pos] == '"' || src[pos] == '<') {
                    pos++;
                    char incp[48];
                    int n = 0;
                    while (src[pos] && src[pos] != '"' && src[pos] != '>' && n < 47) {
                        incp[n++] = src[pos++];
                    }
                    incp[n] = 0;
                    int ino = mfs_resolve(g_cwd, incp);
                    if (ino > 0 && g_inodes[ino].type == FT_FILE && g_inodes[ino].slot >= 0) {
                        char ibuf[MFS_DATA_CAP];
                        CC_WORD *idata = mfs_slot_ptr(g_inodes[ino].slot);
                        int isz = g_inodes[ino].size;
                        if (isz >= MFS_DATA_CAP) isz = MFS_DATA_CAP - 1;
                        int k;
                        for (k = 0; k < isz; k++) ibuf[k] = idata[k];
                        ibuf[isz] = 0;
                        cc_preprocess_str(ibuf, depth + 1);
                    }
                }
            }
            while (src[pos] && src[pos] != '\n') pos++;
            if (src[pos] == '\n') { cc_pp_emit_ch('\n'); pos++; }
            continue;
        }
        /* Normal line */
        pos = ls;
        while (src[pos] && src[pos] != '\n') {
            if (!skipping) cc_pp_emit_ch(src[pos]);
            pos++;
        }
        if (src[pos] == '\n') {
            cc_pp_emit_ch('\n');
            pos++;
        }
    }
}

/* ---- Lexer (reads from CC_PP_BASE in SHRAM Bank 1) ---- */
enum MxTok {
    MT_EOF = 0, MT_ID, MT_NUM, MT_STR,
    MT_INT, MT_VOID, MT_STRUCT, MT_ENUM, MT_TYPEDEF, MT_SIZEOF,
    MT_IF, MT_ELSE, MT_WHILE, MT_DO, MT_FOR, MT_SWITCH, MT_CASE, MT_DEFAULT,
    MT_BREAK, MT_CONTINUE, MT_RETURN,
    MT_LPAREN, MT_RPAREN, MT_LBRACE, MT_RBRACE, MT_LBRACK, MT_RBRACK,
    MT_SEMI, MT_COMMA, MT_DOT, MT_ARROW, MT_QMARK, MT_COLON,
    MT_ASSIGN, MT_PLUSEQ, MT_MINUSEQ, MT_STAREQ, MT_DIVEQ, MT_MODEQ,
    MT_ANDEQ, MT_OREQ, MT_XOREQ, MT_SHLEQ, MT_SHREQ,
    MT_INC, MT_DEC,
    MT_PLUS, MT_MINUS, MT_STAR, MT_SLASH, MT_MOD,
    MT_AMP, MT_PIPE, MT_CARET, MT_TILDE, MT_SHL, MT_SHR, MT_LAND, MT_LOR,
    MT_EQ, MT_NE, MT_LT, MT_LE, MT_GT, MT_GE, MT_BANG
};

int  g_cc_pos;
int  g_cc_tok;
int  g_cc_val;
char g_cc_ident[24];
char g_cc_strbuf[64];

static int cc_ch(int idx) {
    if (idx >= g_cc_pp_len) return 0;
    return peek(CC_PP_BASE + idx);
}

static int cc_find_struct(const char *nm) {
    int i;
    for (i = 0; i < g_cc_nstructs; i++) {
        if (k_strcmp(&g_cc_snames[i * 16], nm) == 0) return i;
    }
    return -1;
}

static int cc_find_field(int sidx, const char *fnm) {
    if (sidx < 0 || sidx >= g_cc_nstructs) return -1;
    int nf = g_cc_snfields[sidx];
    int i;
    for (i = 0; i < nf; i++) {
        if (k_strcmp(&g_cc_flds[(sidx * CC_MAX_FIELDS + i) * 16], fnm) == 0) return i;
    }
    return -1;
}

static void cc_next(void) {
    while (cc_ch(g_cc_pos)) {
        int c = cc_ch(g_cc_pos);
        if (k_isspace(c)) { g_cc_pos++; continue; }
        if (c == '/' && cc_ch(g_cc_pos + 1) == '/') {
            while (cc_ch(g_cc_pos) && cc_ch(g_cc_pos) != '\n') g_cc_pos++;
            continue;
        }
        if (c == '/' && cc_ch(g_cc_pos + 1) == '*') {
            g_cc_pos += 2;
            while (cc_ch(g_cc_pos) && !(cc_ch(g_cc_pos) == '*' && cc_ch(g_cc_pos + 1) == '/')) g_cc_pos++;
            if (cc_ch(g_cc_pos)) g_cc_pos += 2;
            continue;
        }
        break;
    }
    int c = cc_ch(g_cc_pos);
    if (!c) { g_cc_tok = MT_EOF; return; }
    if (c == '\'') {
        g_cc_pos++;
        int ch = cc_ch(g_cc_pos++);
        if (ch == '\\') {
            int e = cc_ch(g_cc_pos++);
            if (e == 'n') ch = '\n';
            else if (e == 't') ch = '\t';
            else if (e == '0') ch = 0;
            else ch = e;
        }
        if (cc_ch(g_cc_pos) == '\'') g_cc_pos++;
        g_cc_val = ch;
        g_cc_tok = MT_NUM;
        return;
    }
    if (c == '"') {
        g_cc_pos++;
        int n = 0;
        while (cc_ch(g_cc_pos) && cc_ch(g_cc_pos) != '"') {
            int ch = cc_ch(g_cc_pos++);
            if (ch == '\\' && cc_ch(g_cc_pos)) {
                int esc = cc_ch(g_cc_pos++);
                if (esc == 'n') ch = '\n';
                else if (esc == 't') ch = '\t';
                else if (esc == '\\') ch = '\\';
                else if (esc == '"') ch = '"';
                else ch = esc;
            }
            if (n < 63) g_cc_strbuf[n++] = ch;
        }
        g_cc_strbuf[n] = 0;
        if (cc_ch(g_cc_pos) == '"') g_cc_pos++;
        g_cc_tok = MT_STR;
        return;
    }
    if (k_isdigit(c)) {
        int v = 0;
        if (c == '0' && (cc_ch(g_cc_pos + 1) == 'x' || cc_ch(g_cc_pos + 1) == 'X')) {
            g_cc_pos += 2;
            while (1) {
                int hc = cc_ch(g_cc_pos);
                if (hc >= '0' && hc <= '9') v = v * 16 + (hc - '0');
                else if (hc >= 'a' && hc <= 'f') v = v * 16 + (hc - 'a' + 10);
                else if (hc >= 'A' && hc <= 'F') v = v * 16 + (hc - 'A' + 10);
                else break;
                g_cc_pos++;
            }
        } else {
            while (k_isdigit(cc_ch(g_cc_pos))) v = v * 10 + (cc_ch(g_cc_pos++) - '0');
        }
        g_cc_val = v;
        g_cc_tok = MT_NUM;
        return;
    }
    if (k_isalpha(c)) {
        int n = 0;
        while (k_isalnum(cc_ch(g_cc_pos))) {
            if (n < 23) g_cc_ident[n++] = cc_ch(g_cc_pos);
            g_cc_pos++;
        }
        g_cc_ident[n] = 0;
        int mi = cc_find_macro(g_cc_ident);
        if (mi >= 0) { g_cc_val = g_cc_mvals[mi]; g_cc_tok = MT_NUM; return; }
        if (k_strcmp(g_cc_ident, "int") == 0 || k_strcmp(g_cc_ident, "char") == 0 ||
            k_strcmp(g_cc_ident, "short") == 0 || k_strcmp(g_cc_ident, "long") == 0 ||
            k_strcmp(g_cc_ident, "unsigned") == 0 || k_strcmp(g_cc_ident, "signed") == 0) g_cc_tok = MT_INT;
        else if (k_strcmp(g_cc_ident, "const") == 0 || k_strcmp(g_cc_ident, "static") == 0) {
            cc_next(); return; /* skip storage/cv qualifiers */
        }
        else if (k_strcmp(g_cc_ident, "void") == 0)     g_cc_tok = MT_VOID;
        else if (k_strcmp(g_cc_ident, "struct") == 0)   g_cc_tok = MT_STRUCT;
        else if (k_strcmp(g_cc_ident, "enum") == 0)     g_cc_tok = MT_ENUM;
        else if (k_strcmp(g_cc_ident, "typedef") == 0)  g_cc_tok = MT_TYPEDEF;
        else if (k_strcmp(g_cc_ident, "sizeof") == 0)   g_cc_tok = MT_SIZEOF;
        else if (k_strcmp(g_cc_ident, "if") == 0)       g_cc_tok = MT_IF;
        else if (k_strcmp(g_cc_ident, "else") == 0)     g_cc_tok = MT_ELSE;
        else if (k_strcmp(g_cc_ident, "while") == 0)    g_cc_tok = MT_WHILE;
        else if (k_strcmp(g_cc_ident, "do") == 0)       g_cc_tok = MT_DO;
        else if (k_strcmp(g_cc_ident, "for") == 0)      g_cc_tok = MT_FOR;
        else if (k_strcmp(g_cc_ident, "switch") == 0)   g_cc_tok = MT_SWITCH;
        else if (k_strcmp(g_cc_ident, "case") == 0)     g_cc_tok = MT_CASE;
        else if (k_strcmp(g_cc_ident, "default") == 0)  g_cc_tok = MT_DEFAULT;
        else if (k_strcmp(g_cc_ident, "break") == 0)    g_cc_tok = MT_BREAK;
        else if (k_strcmp(g_cc_ident, "continue") == 0) g_cc_tok = MT_CONTINUE;
        else if (k_strcmp(g_cc_ident, "return") == 0)   g_cc_tok = MT_RETURN;
        else g_cc_tok = MT_ID;
        return;
    }
    int c2 = cc_ch(g_cc_pos + 1);
    int c3 = cc_ch(g_cc_pos + 2);
    if (c == '<' && c2 == '<' && c3 == '=') { g_cc_pos += 3; g_cc_tok = MT_SHLEQ; return; }
    if (c == '>' && c2 == '>' && c3 == '=') { g_cc_pos += 3; g_cc_tok = MT_SHREQ; return; }
    if (c == '-' && c2 == '>') { g_cc_pos += 2; g_cc_tok = MT_ARROW;   return; }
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
    if (c == '/' && c2 == '=') { g_cc_pos += 2; g_cc_tok = MT_DIVEQ;   return; }
    if (c == '%' && c2 == '=') { g_cc_pos += 2; g_cc_tok = MT_MODEQ;   return; }
    if (c == '&' && c2 == '=') { g_cc_pos += 2; g_cc_tok = MT_ANDEQ;   return; }
    if (c == '|' && c2 == '=') { g_cc_pos += 2; g_cc_tok = MT_OREQ;    return; }
    if (c == '^' && c2 == '=') { g_cc_pos += 2; g_cc_tok = MT_XOREQ;   return; }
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
    else if (c == '.') g_cc_tok = MT_DOT;
    else if (c == '?') g_cc_tok = MT_QMARK;
    else if (c == ':') g_cc_tok = MT_COLON;
    else if (c == '=') g_cc_tok = MT_ASSIGN;
    else if (c == '+') g_cc_tok = MT_PLUS;
    else if (c == '-') g_cc_tok = MT_MINUS;
    else if (c == '*') g_cc_tok = MT_STAR;
    else if (c == '/') g_cc_tok = MT_SLASH;
    else if (c == '%') g_cc_tok = MT_MOD;
    else if (c == '&') g_cc_tok = MT_AMP;
    else if (c == '|') g_cc_tok = MT_PIPE;
    else if (c == '^') g_cc_tok = MT_CARET;
    else if (c == '~') g_cc_tok = MT_TILDE;
    else if (c == '<') g_cc_tok = MT_LT;
    else if (c == '>') g_cc_tok = MT_GT;
    else if (c == '!') g_cc_tok = MT_BANG;
    else { g_cc_err = 1; g_cc_tok = MT_EOF; }
}

static void cc_expect(int t) {
    if (g_cc_tok == t) cc_next();
    else g_cc_err = 1;
}

static int cc_find_local_idx(const char *nm) {
    int i;
    for (i = 0; i < g_cc_nvars; i++) {
        if (k_strcmp(&g_cc_lvars[i * 16], nm) == 0) return i;
    }
    return -1;
}

static int cc_add_local(const char *nm, int off, int is_arr, int stype) {
    if (g_cc_nvars >= CC_MAX_LOCALS) { g_cc_err = 1; return -1; }
    k_strncpy(&g_cc_lvars[g_cc_nvars * 16], nm, 16);
    g_cc_loffs[g_cc_nvars]  = off;
    g_cc_lisarr[g_cc_nvars] = is_arr;
    g_cc_lstype[g_cc_nvars] = stype;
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
        g_cc_gpatch_idx[g_cc_ngpatches]  = gidx;
        g_cc_ngpatches++;
    } else g_cc_err = 1;
}

static int cc_pow2(int v) {
    if (v == 2) return 1;
    if (v == 4) return 2;
    if (v == 8) return 3;
    if (v == 16) return 4;
    if (v == 32) return 5;
    if (v == 64) return 6;
    return -1;
}

static void cc_materialize(int is_c, int cval) {
    if (is_c) cc_imm_ra(cval);
}

/* Returns struct index (>=0) or -1 for scalar; consumes type + '*' pointers */
static int cc_parse_type(int *out_is_ptr) {
    int st = -1;
    if (out_is_ptr) *out_is_ptr = 0;
    if (g_cc_tok == MT_STRUCT) {
        cc_next();
        if (g_cc_tok == MT_ID) { st = cc_find_struct(g_cc_ident); cc_next(); }
    } else if (g_cc_tok == MT_ID && cc_find_struct(g_cc_ident) >= 0) {
        st = cc_find_struct(g_cc_ident);
        cc_next();
    } else if (g_cc_tok == MT_INT || g_cc_tok == MT_VOID) {
        while (g_cc_tok == MT_INT || g_cc_tok == MT_VOID) cc_next();
    } else {
        return -2; /* not a type */
    }
    while (g_cc_tok == MT_STAR) {
        if (out_is_ptr) *out_is_ptr = 1;
        cc_next();
    }
    return st;
}

static int cc_is_type_start(void) {
    if (g_cc_tok == MT_INT || g_cc_tok == MT_VOID || g_cc_tok == MT_STRUCT) return 1;
    if (g_cc_tok == MT_ID && cc_find_struct(g_cc_ident) >= 0) return 1;
    return 0;
}

/* ---- Expression Parser with Full Lvalue, Pointers, Structs, and -O2 Constant Folding ---- */
static void cc_expr_c(int *is_c, int *cval);
static void cc_assign_c(int *is_c, int *cval);

static void cc_expr(void) {
    int ic = 0, cv = 0;
    cc_expr_c(&ic, &cv);
    cc_materialize(ic, cv);
}

static void cc_emit_sys(int sysno, int nargs) {
    cc_expect(MT_LPAREN);
    cc_imm_ra(sysno); cc_push_ra();
    int i, a_pushed = 0;
    for (i = 0; i < nargs; i++) {
        if (i > 0) cc_expect(MT_COMMA);
        cc_expr();
        cc_push_ra();
        a_pushed++;
    }
    cc_expect(MT_RPAREN);
    while (a_pushed < 3) { cc_imm_ra(0); cc_push_ra(); a_pushed++; }
    cc_emit_syscall_call();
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

/* Compute address of an lvalue into RA, or return -1 if not an address-bearing expr.
 * Sets *out_stype to struct index if applicable. */
static int cc_emit_base_addr(const char *nm, int *out_stype, int *out_is_arr) {
    *out_stype = -1;
    *out_is_arr = 0;
    int li = cc_find_local_idx(nm);
    if (li >= 0) {
        *out_stype = g_cc_lstype[li];
        *out_is_arr = g_cc_lisarr[li];
        cc_swi1(0, MX_REL_FP, 0, MX_RA, g_cc_loffs[li]); /* FP + off ~> RA */
        return 1;
    }
    int gi = cc_find_global(nm);
    if (gi >= 0) {
        *out_stype = g_cc_gstype[gi];
        *out_is_arr = (g_cc_gsizes[gi] > 1 || g_cc_gstype[gi] >= 0);
        cc_emit_global_addr(gi, MX_RA);
        return 1;
    }
    return 0;
}

/* Parse postfix ops ([idx], .field, ->field, ++, --) on an address in RA (if is_lval=1) */
static void cc_postfix_lval(int *is_lval, int *stype, int is_arr) {
    while (g_cc_tok == MT_LBRACK || g_cc_tok == MT_DOT || g_cc_tok == MT_ARROW ||
           g_cc_tok == MT_INC || g_cc_tok == MT_DEC) {
        if (g_cc_tok == MT_LBRACK) {
            /* If scalar pointer (not array), deref once to get pointer value */
            if (*is_lval && !is_arr) cc_swi1(0, MX_REL_RA, 1, MX_RA, 0);
            is_arr = 0;
            cc_push_ra();
            cc_next();
            cc_expr();
            cc_expect(MT_RBRACK);
            cc_emit_alu_imm_or_pop(20, 0, 0);
            *is_lval = 1;
        } else if (g_cc_tok == MT_DOT || g_cc_tok == MT_ARROW) {
            int is_arrow = (g_cc_tok == MT_ARROW);
            if (is_arrow && *is_lval) cc_swi1(0, MX_REL_RA, 1, MX_RA, 0);
            cc_next();
            if (g_cc_tok != MT_ID) { g_cc_err = 1; return; }
            int foff = cc_find_field(*stype, g_cc_ident);
            if (foff < 0) {
                /* Search all structs if pointer type was erased */
                int s;
                for (s = 0; s < g_cc_nstructs && foff < 0; s++) foff = cc_find_field(s, g_cc_ident);
            }
            if (foff < 0) { g_cc_err = 1; return; }
            cc_next();
            if (foff > 0) cc_emit_alu_imm_or_pop(20, 1, foff);
            is_arr = 0;
            *is_lval = 1;
        } else if (g_cc_tok == MT_INC || g_cc_tok == MT_DEC) {
            int alu = (g_cc_tok == MT_INC) ? 20 : 21;
            cc_next();
            /* RA holds address -> save addr in RB, load old in RA, store old+/-1 */
            cc_swi1(0, 0, 1, MX_RB, MX_RA);
            cc_swi1(0, MX_REL_RB, 1, MX_RA, 0);
            cc_swi1(0, 0, 1, 16, MX_RA);
            cc_swi1(0, 0, 0, 17, 1);
            cc_swi1(MX_REL_RB, 0, 1, 0, alu);
            *is_lval = 0;
            return;
        }
    }
}

static void cc_unary_c(int *is_c, int *cval, int *out_is_lval) {
    *is_c = 0; *cval = 0; *out_is_lval = 0;

    if (g_cc_tok == MT_NUM) {
        if (g_cc_opt >= 2) { *is_c = 1; *cval = g_cc_val; }
        else cc_imm_ra(g_cc_val);
        cc_next();
        return;
    }
    if (g_cc_tok == MT_STR) {
        int off = g_cc_str_len, i = 0;
        while (g_cc_strbuf[i] && g_cc_str_len < CC_STR_POOL - 1) g_cc_str_pool[g_cc_str_len++] = g_cc_strbuf[i++];
        g_cc_str_pool[g_cc_str_len++] = 0;
        int pslot = cc_swi0(0, 0, 0, MX_RA, 0);
        if (g_cc_nstrs < CC_MAX_STRS) {
            g_cc_str_patch[g_cc_nstrs] = pslot;
            g_cc_str_off[g_cc_nstrs] = off;
            g_cc_nstrs++;
        } else g_cc_err = 1;
        cc_next();
        return;
    }
    if (g_cc_tok == MT_SIZEOF) {
        cc_next();
        cc_expect(MT_LPAREN);
        int sz = 1;
        if (cc_is_type_start()) {
            int is_p = 0;
            int st = cc_parse_type(&is_p);
            if (!is_p && st >= 0) sz = g_cc_snfields[st];
        } else if (g_cc_tok == MT_ID) {
            int li = cc_find_local_idx(g_cc_ident);
            int gi = cc_find_global(g_cc_ident);
            if (li >= 0 && g_cc_lstype[li] >= 0) sz = g_cc_snfields[g_cc_lstype[li]];
            else if (gi >= 0) sz = g_cc_gsizes[gi];
            cc_next();
        }
        cc_expect(MT_RPAREN);
        if (g_cc_opt >= 2) { *is_c = 1; *cval = sz; }
        else cc_imm_ra(sz);
        return;
    }
    if (g_cc_tok == MT_LPAREN) {
        cc_next();
        if (cc_is_type_start()) {
            int is_p = 0;
            cc_parse_type(&is_p);
            cc_expect(MT_RPAREN);
            cc_unary_c(is_c, cval, out_is_lval);
            return;
        }
        cc_expr_c(is_c, cval);
        cc_expect(MT_RPAREN);
        return;
    }
    if (g_cc_tok == MT_MINUS) {
        cc_next();
        int ic = 0, cv = 0, lv = 0;
        cc_unary_c(&ic, &cv, &lv);
        if (lv) cc_swi1(0, MX_REL_RA, 1, MX_RA, 0);
        if (ic) { *is_c = 1; *cval = -cv; return; }
        cc_swi1(0, 0, 0, 16, 0);
        cc_swi1(0, 0, 1, 17, MX_RA);
        cc_swi1(0, 0, 1, MX_RA, 21);
        return;
    }
    if (g_cc_tok == MT_BANG) {
        cc_next();
        int ic = 0, cv = 0, lv = 0;
        cc_unary_c(&ic, &cv, &lv);
        if (lv) cc_swi1(0, MX_REL_RA, 1, MX_RA, 0);
        if (ic) { *is_c = 1; *cval = !cv; return; }
        cc_swi1(0, 0, 1, 16, MX_RA);
        cc_swi1(0, 0, 0, 17, 0);
        cc_swi1(0, 0, 1, MX_RA, 29);
        return;
    }
    if (g_cc_tok == MT_TILDE) {
        cc_next();
        int ic = 0, cv = 0, lv = 0;
        cc_unary_c(&ic, &cv, &lv);
        if (lv) cc_swi1(0, MX_REL_RA, 1, MX_RA, 0);
        if (ic) { *is_c = 1; *cval = ~cv; return; }
        cc_swi1(0, 0, 1, 16, MX_RA);
        cc_swi1(0, 0, 0, 17, -1);
        cc_swi1(0, 0, 1, MX_RA, 25);
        return;
    }
    if (g_cc_tok == MT_INC || g_cc_tok == MT_DEC) {
        int alu = (g_cc_tok == MT_INC) ? 20 : 21;
        cc_next();
        int ic = 0, cv = 0, lv = 0;
        cc_unary_c(&ic, &cv, &lv);
        if (!lv) { g_cc_err = 1; return; }
        cc_swi1(0, 0, 1, MX_RB, MX_RA);
        cc_swi1(0, MX_REL_RB, 1, 16, 0);
        cc_swi1(0, 0, 0, 17, 1);
        cc_swi1(0, 0, 1, MX_RA, alu);
        cc_swi1(MX_REL_RB, 0, 1, 0, MX_RA);
        return;
    }
    if (g_cc_tok == MT_AMP) {
        cc_next();
        int ic = 0, cv = 0, lv = 0;
        cc_unary_c(&ic, &cv, &lv);
        /* Address is already in RA! */
        return;
    }
    if (g_cc_tok == MT_STAR) {
        cc_next();
        int ic = 0, cv = 0, lv = 0;
        cc_unary_c(&ic, &cv, &lv);
        if (lv) cc_swi1(0, MX_REL_RA, 1, MX_RA, 0);
        cc_materialize(ic, cv);
        *out_is_lval = 1;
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
            if (k_strcmp(nm, "call_addr") == 0) {
                cc_expect(MT_LPAREN); cc_expr(); cc_expect(MT_RPAREN);
                cc_swi1(0, 0, 1, MX_IP, MX_RA);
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
            cc_expect(MT_LPAREN);
            int nargs = 0;
            if (g_cc_tok != MT_RPAREN) {
                while (1) {
                    cc_expr(); cc_push_ra(); nargs++;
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
        int st = -1, is_arr = 0;
        if (!cc_emit_base_addr(nm, &st, &is_arr)) {
            /* Might be function address (&fn) */
            int pslot = cc_swi0(0, 0, 0, MX_RA, 0);
            if (g_cc_ncpatches < CC_MAX_PATCHES) {
                g_cc_cpatch_slot[g_cc_ncpatches] = pslot;
                k_strncpy(&g_cc_cpatch_name[g_cc_ncpatches * 16], nm, 16);
                g_cc_ncpatches++;
            } else g_cc_err = 1;
            return;
        }
        int had_post = (g_cc_tok == MT_LBRACK || g_cc_tok == MT_DOT || g_cc_tok == MT_ARROW);
        int lv = 1;
        cc_postfix_lval(&lv, &st, is_arr);
        /* Array decay to pointer only if no indexing/member op was applied */
        if (is_arr && !had_post && st < 0) lv = 0;
        *out_is_lval = lv;
        return;
    }
    g_cc_err = 1;
}

static void cc_rval_unary_c(int *is_c, int *cval) {
    int lv = 0;
    cc_unary_c(is_c, cval, &lv);
    if (lv) cc_swi1(0, MX_REL_RA, 1, MX_RA, 0);
}

static void cc_mul_c(int *is_c, int *cval) {
    cc_rval_unary_c(is_c, cval);
    while (g_cc_tok == MT_STAR || g_cc_tok == MT_SLASH || g_cc_tok == MT_MOD) {
        int op = g_cc_tok;
        cc_next();
        if (*is_c) {
            int rc = 0, rv = 0;
            cc_rval_unary_c(&rc, &rv);
            if (rc) {
                if (op == MT_STAR) *cval = (*cval) * rv;
                else if (op == MT_SLASH && rv != 0) *cval = (*cval) / rv;
                else if (op == MT_MOD && rv != 0) *cval = (*cval) % rv;
                continue;
            }
            if (op == MT_STAR) {
                if (*cval == 0) { cc_imm_ra(0); *is_c = 0; continue; }
                if (*cval == 1) { *is_c = 0; continue; }
                int sh = (g_cc_opt >= 2) ? cc_pow2(*cval) : -1;
                if (sh > 0) { cc_emit_alu_imm_or_pop(26, 1, sh); *is_c = 0; continue; }
                cc_emit_alu_imm_or_pop(22, 1, *cval);
                *is_c = 0; continue;
            }
            cc_swi1(0, 0, 1, MX_RB, MX_RA);
            cc_imm_ra(op == MT_SLASH ? SYS_SDIV : SYS_SMOD); cc_push_ra();
            cc_imm_ra(*cval); cc_push_ra();
            cc_swi1(0, 0, 1, MX_RA, MX_RB); cc_push_ra();
            cc_imm_ra(0); cc_push_ra();
            cc_emit_syscall_call();
            *is_c = 0; continue;
        }
        if (g_cc_opt >= 2 && g_cc_tok == MT_NUM) {
            int rv = g_cc_val; cc_next();
            if (op == MT_STAR) {
                if (rv == 0) cc_imm_ra(0);
                else if (rv != 1) {
                    int sh = cc_pow2(rv);
                    if (sh > 0) cc_emit_alu_imm_or_pop(26, 1, sh);
                    else cc_emit_alu_imm_or_pop(22, 1, rv);
                }
                continue;
            }
            if (op == MT_SLASH && cc_pow2(rv) > 0) { cc_emit_alu_imm_or_pop(28, 1, cc_pow2(rv)); continue; }
            if (op == MT_MOD && cc_pow2(rv) > 0)   { cc_emit_alu_imm_or_pop(23, 1, rv - 1); continue; }
            cc_swi1(0, 0, 1, MX_RB, MX_RA);
            cc_imm_ra(op == MT_SLASH ? SYS_SDIV : SYS_SMOD); cc_push_ra();
            cc_swi1(0, 0, 1, MX_RA, MX_RB); cc_push_ra();
            cc_imm_ra(rv); cc_push_ra();
            cc_imm_ra(0); cc_push_ra();
            cc_emit_syscall_call();
            continue;
        }
        cc_push_ra();
        int rc = 0, rv = 0;
        cc_rval_unary_c(&rc, &rv);
        cc_materialize(rc, rv);
        if (op == MT_STAR) cc_emit_alu_imm_or_pop(22, 0, 0);
        else {
            cc_pop_reg(MX_RB);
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
            if (rc) { *cval = (op == MT_PLUS) ? (*cval + rv) : (*cval - rv); continue; }
            if (op == MT_PLUS && *cval == 0) { *is_c = 0; continue; }
            cc_imm_reg(16, *cval);
            cc_swi1(0, 0, 1, 17, MX_RA);
            cc_swi1(0, 0, 1, MX_RA, alu);
            *is_c = 0; continue;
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
            if (rc) { *cval = (op == MT_SHL) ? (*cval << rv) : (*cval >> rv); continue; }
            cc_imm_reg(16, *cval);
            cc_swi1(0, 0, 1, 17, MX_RA);
            cc_swi1(0, 0, 1, MX_RA, alu);
            *is_c = 0; continue;
        }
        cc_push_ra();
        int rc = 0, rv = 0;
        cc_add_c(&rc, &rv);
        if (rc) { cc_pop_reg(MX_RA); if (rv != 0) cc_emit_alu_imm_or_pop(alu, 1, rv); }
        else cc_emit_alu_imm_or_pop(alu, 0, 0);
    }
}

static void cc_rel_c(int *is_c, int *cval) {
    cc_shift_c(is_c, cval);
    while (g_cc_tok == MT_LT || g_cc_tok == MT_LE || g_cc_tok == MT_GT || g_cc_tok == MT_GE ||
           g_cc_tok == MT_EQ || g_cc_tok == MT_NE) {
        int t = g_cc_tok;
        cc_next();
        if (*is_c) {
            int rc = 0, rv = 0;
            cc_shift_c(&rc, &rv);
            if (rc) {
                if (t == MT_LT) *cval = (*cval < rv);
                else if (t == MT_LE) *cval = (*cval <= rv);
                else if (t == MT_GT) *cval = (*cval > rv);
                else if (t == MT_GE) *cval = (*cval >= rv);
                else if (t == MT_EQ) *cval = (*cval == rv);
                else *cval = (*cval != rv);
                continue;
            }
            cc_swi1(0, 0, 1, MX_RB, MX_RA);
            cc_imm_ra(*cval);
            cc_push_ra();
            cc_swi1(0, 0, 1, MX_RA, MX_RB);
            *is_c = 0;
        } else {
            cc_push_ra();
            int rc = 0, rv = 0;
            cc_shift_c(&rc, &rv);
            if (rc && (t == MT_LT || t == MT_EQ)) {
                cc_pop_reg(MX_RA);
                cc_emit_alu_imm_or_pop(t == MT_EQ ? 29 : 30, 1, rv);
                continue;
            }
            cc_materialize(rc, rv);
        }
        if (t == MT_EQ)      cc_emit_alu_imm_or_pop(29, 0, 0);
        else if (t == MT_LT) cc_emit_alu_imm_or_pop(30, 0, 0);
        else if (t == MT_NE) {
            cc_emit_alu_imm_or_pop(29, 0, 0);
            cc_swi1(0, 0, 1, 16, MX_RA); cc_swi1(0, 0, 0, 17, 0); cc_swi1(0, 0, 1, MX_RA, 29);
        } else if (t == MT_GT) {
            cc_pop_reg(MX_RB);
            cc_swi1(0, 0, 1, 16, MX_RA); cc_swi1(0, 0, 1, 17, MX_RB); cc_swi1(0, 0, 1, MX_RA, 30);
        } else if (t == MT_LE) {
            cc_pop_reg(MX_RB);
            cc_swi1(0, 0, 1, 16, MX_RA); cc_swi1(0, 0, 1, 17, MX_RB);
            cc_swi1(0, 0, 1, 16, 30); cc_swi1(0, 0, 0, 17, 0); cc_swi1(0, 0, 1, MX_RA, 29);
        } else if (t == MT_GE) {
            cc_emit_alu_imm_or_pop(30, 0, 0);
            cc_swi1(0, 0, 1, 16, MX_RA); cc_swi1(0, 0, 0, 17, 0); cc_swi1(0, 0, 1, MX_RA, 29);
        }
    }
}

static void cc_bit_c(int *is_c, int *cval) {
    cc_rel_c(is_c, cval);
    while (g_cc_tok == MT_AMP || g_cc_tok == MT_PIPE || g_cc_tok == MT_CARET) {
        int op = g_cc_tok;
        int alu = (op == MT_AMP) ? 23 : ((op == MT_PIPE) ? 24 : 25);
        cc_next();
        if (*is_c) {
            int rc = 0, rv = 0;
            cc_rel_c(&rc, &rv);
            if (rc) {
                if (op == MT_AMP) *cval = (*cval) & rv;
                else if (op == MT_PIPE) *cval = (*cval) | rv;
                else *cval = (*cval) ^ rv;
                continue;
            }
            cc_imm_reg(16, *cval);
            cc_swi1(0, 0, 1, 17, MX_RA);
            cc_swi1(0, 0, 1, MX_RA, alu);
            *is_c = 0; continue;
        }
        cc_push_ra();
        int rc = 0, rv = 0;
        cc_rel_c(&rc, &rv);
        if (rc) { cc_pop_reg(MX_RA); cc_emit_alu_imm_or_pop(alu, 1, rv); }
        else cc_emit_alu_imm_or_pop(alu, 0, 0);
    }
}

/* Short-circuit && and || */
static void cc_logic_c(int *is_c, int *cval) {
    cc_bit_c(is_c, cval);
    while (g_cc_tok == MT_LAND || g_cc_tok == MT_LOR) {
        int is_and = (g_cc_tok == MT_LAND);
        cc_next();
        cc_materialize(*is_c, *cval);
        *is_c = 0;
        cc_swi1(0, 0, 1, MX_RC, MX_RA);
        int p_t = cc_swi0(0, 0, 0, MX_RA, 0);
        int p_f = cc_swi0(0, 0, 0, MX_RB, 0);
        cc_swi1(0, 0, 1, MX_IP, MX_SW);
        if (is_and) {
            g_cc_out[p_t] = g_cc_base_addr + g_cc_len;
            int rc = 0, rv = 0; cc_bit_c(&rc, &rv); cc_materialize(rc, rv);
            cc_swi1(0, 0, 1, 16, MX_RA); cc_swi1(0, 0, 0, 17, 0);
            cc_swi1(0, 0, 1, 16, 29); cc_swi1(0, 0, 0, 17, 0); cc_swi1(0, 0, 1, MX_RA, 29);
            int p_end = cc_swi0(0, 0, 0, MX_IP, 0);
            g_cc_out[p_f] = g_cc_base_addr + g_cc_len;
            cc_imm_ra(0);
            g_cc_out[p_end] = g_cc_base_addr + g_cc_len;
        } else {
            g_cc_out[p_f] = g_cc_base_addr + g_cc_len;
            int rc = 0, rv = 0; cc_bit_c(&rc, &rv); cc_materialize(rc, rv);
            cc_swi1(0, 0, 1, 16, MX_RA); cc_swi1(0, 0, 0, 17, 0);
            cc_swi1(0, 0, 1, 16, 29); cc_swi1(0, 0, 0, 17, 0); cc_swi1(0, 0, 1, MX_RA, 29);
            int p_end = cc_swi0(0, 0, 0, MX_IP, 0);
            g_cc_out[p_t] = g_cc_base_addr + g_cc_len;
            cc_imm_ra(1);
            g_cc_out[p_end] = g_cc_base_addr + g_cc_len;
        }
    }
}

/* Ternary cond ? a : b */
static void cc_ternary_c(int *is_c, int *cval) {
    cc_logic_c(is_c, cval);
    if (g_cc_tok == MT_QMARK) {
        cc_next();
        if (*is_c) {
            int cond = *cval;
            *is_c = 0;
            if (cond) {
                cc_expr_c(is_c, cval);
                cc_expect(MT_COLON);
                int dummy_len = g_cc_len;
                int dc = 0, dv = 0; cc_ternary_c(&dc, &dv);
                g_cc_len = dummy_len; /* discard dead branch */
            } else {
                int dummy_len = g_cc_len;
                int dc = 0, dv = 0; cc_expr_c(&dc, &dv);
                g_cc_len = dummy_len;
                cc_expect(MT_COLON);
                cc_ternary_c(is_c, cval);
            }
            return;
        }
        cc_swi1(0, 0, 1, MX_RC, MX_RA);
        int p_t = cc_swi0(0, 0, 0, MX_RA, 0);
        int p_f = cc_swi0(0, 0, 0, MX_RB, 0);
        cc_swi1(0, 0, 1, MX_IP, MX_SW);
        g_cc_out[p_t] = g_cc_base_addr + g_cc_len;
        cc_expr();
        int p_end = cc_swi0(0, 0, 0, MX_IP, 0);
        cc_expect(MT_COLON);
        g_cc_out[p_f] = g_cc_base_addr + g_cc_len;
        int rc = 0, rv = 0; cc_ternary_c(&rc, &rv); cc_materialize(rc, rv);
        g_cc_out[p_end] = g_cc_base_addr + g_cc_len;
    }
}

/* Assignment expressions (lvalue = rhs, lvalue += rhs, etc.) */
static int cc_is_assign_op(int t) {
    return t == MT_ASSIGN || t == MT_PLUSEQ || t == MT_MINUSEQ || t == MT_STAREQ ||
           t == MT_DIVEQ || t == MT_MODEQ || t == MT_ANDEQ || t == MT_OREQ ||
           t == MT_XOREQ || t == MT_SHLEQ || t == MT_SHREQ;
}

static void cc_assign_c(int *is_c, int *cval) {
    /* Try parsing a unary lvalue if next token could be an assignment target */
    int saved_pos = g_cc_pos;
    int saved_tok = g_cc_tok;
    int saved_val = g_cc_val;
    int saved_len = g_cc_len;
    int saved_cp  = g_cc_ncpatches;
    int saved_gp  = g_cc_ngpatches;
    char saved_id[24];
    k_strncpy(saved_id, g_cc_ident, 24);

    if (g_cc_tok == MT_ID || g_cc_tok == MT_STAR) {
        int ic = 0, cv = 0, lv = 0;
        cc_unary_c(&ic, &cv, &lv);
        if (lv && cc_is_assign_op(g_cc_tok)) {
            int op = g_cc_tok;
            cc_next();
            cc_push_ra(); /* save target address */
            int rc = 0, rv = 0;
            cc_assign_c(&rc, &rv);
            cc_materialize(rc, rv);
            cc_pop_reg(MX_RB); /* RB = target address, RA = rhs */
            if (op == MT_ASSIGN) {
                cc_swi1(MX_REL_RB, 0, 1, 0, MX_RA);
            } else if (op == MT_DIVEQ || op == MT_MODEQ) {
                cc_push_ra(); /* save rhs */
                cc_swi1(0, 0, 1, MX_RC, MX_RB);
                cc_push_ra(); /* placeholder */
                cc_pop_reg(MX_RA);
                /* Call SYS_SDIV/SYS_SMOD(*RB, rhs) */
                cc_pop_reg(MX_RA); /* rhs */
                cc_swi1(0, 0, 1, MX_RC, MX_RA); /* RC = rhs */
                cc_push_ra(); /* dummy? No, save RB on stack */
                cc_swi1(0, MX_REL_SP, 0, MX_SP, -1);
                cc_swi1(MX_REL_SP, 0, 1, 0, MX_RB);
                cc_imm_ra(op == MT_DIVEQ ? SYS_SDIV : SYS_SMOD); cc_push_ra();
                cc_swi1(0, MX_REL_RB, 1, MX_RA, 0); cc_push_ra();
                cc_swi1(0, 0, 1, MX_RA, MX_RC); cc_push_ra();
                cc_imm_ra(0); cc_push_ra();
                cc_emit_syscall_call();
                cc_pop_reg(MX_RB);
                cc_swi1(MX_REL_RB, 0, 1, 0, MX_RA);
            } else {
                int alu = 20;
                if (op == MT_MINUSEQ) alu = 21;
                else if (op == MT_STAREQ) alu = 22;
                else if (op == MT_ANDEQ)  alu = 23;
                else if (op == MT_OREQ)   alu = 24;
                else if (op == MT_XOREQ)  alu = 25;
                else if (op == MT_SHLEQ)  alu = 26;
                else if (op == MT_SHREQ)  alu = 28;
                cc_swi1(0, MX_REL_RB, 1, 16, 0);
                cc_swi1(0, 0, 1, 17, MX_RA);
                cc_swi1(0, 0, 1, MX_RA, alu);
                cc_swi1(MX_REL_RB, 0, 1, 0, MX_RA);
            }
            *is_c = 0; *cval = 0;
            return;
        }
        /* Not an assignment: rewind cleanly! */
        g_cc_pos = saved_pos;
        g_cc_tok = saved_tok;
        g_cc_val = saved_val;
        g_cc_len = saved_len;
        g_cc_ncpatches = saved_cp;
        g_cc_ngpatches = saved_gp;
        k_strncpy(g_cc_ident, saved_id, 24);
    }
    cc_ternary_c(is_c, cval);
}

static void cc_expr_c(int *is_c, int *cval) { cc_assign_c(is_c, cval); }

static void cc_emit_epilogue(void) {
    cc_swi1(0, 0, 1, MX_SP, MX_FP);
    cc_pop_reg(MX_FP);
    cc_pop_reg(MX_RP);
    cc_swi1(0, 0, 1, MX_IP, MX_RP);
}

static void cc_stmt(void);

static void cc_block(void) {
    cc_expect(MT_LBRACE);
    while (g_cc_tok != MT_RBRACE && g_cc_tok != MT_EOF && !g_cc_err) cc_stmt();
    cc_expect(MT_RBRACE);
}

static void cc_stmt(void) {
    if (g_cc_tok == MT_LBRACE) { cc_block(); return; }
    if (g_cc_tok == MT_SEMI)   { cc_next(); return; }

    /* Local variable / local array / local struct declaration */
    if (cc_is_type_start()) {
        int is_p = 0;
        int st = cc_parse_type(&is_p);
        while (1) {
            if (g_cc_tok == MT_STAR) { is_p = 1; cc_next(); }
            if (g_cc_tok != MT_ID) { g_cc_err = 1; return; }
            char vnm[24];
            k_strncpy(vnm, g_cc_ident, 24);
            cc_next();
            int arr_sz = 1;
            int is_arr = 0;
            if (g_cc_tok == MT_LBRACK) {
                is_arr = 1;
                cc_next();
                if (g_cc_tok == MT_NUM) { arr_sz = g_cc_val; cc_next(); }
                cc_expect(MT_RBRACK);
            }
            if (!is_p && st >= 0) { arr_sz *= g_cc_snfields[st]; is_arr = 1; }
            g_cc_nlocals += arr_sz;
            int off = -g_cc_nlocals;
            cc_add_local(vnm, off, is_arr, st);
            if (g_cc_tok == MT_ASSIGN) {
                cc_next();
                cc_expr();
                cc_swi1(MX_REL_FP, 0, 1, off, MX_RA);
            } else if (!is_arr) {
                cc_swi1(MX_REL_FP, 0, 0, off, 0);
            }
            if (g_cc_tok == MT_COMMA) { cc_next(); continue; }
            break;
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
        if (g_cc_nbrk < 24) g_cc_brk_slots[g_cc_nbrk++] = slot;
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
        int ic = 0, cv = 0;
        cc_expr_c(&ic, &cv);
        cc_expect(MT_RPAREN);
        /* Dead-branch elimination in -O2! */
        if (ic) {
            if (cv) {
                cc_stmt();
                if (g_cc_tok == MT_ELSE) {
                    cc_next();
                    int sl = g_cc_len; cc_stmt(); g_cc_len = sl;
                }
            } else {
                int sl = g_cc_len; cc_stmt(); g_cc_len = sl;
                if (g_cc_tok == MT_ELSE) { cc_next(); cc_stmt(); }
            }
            return;
        }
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
    if (g_cc_tok == MT_DO) {
        cc_next();
        int saved_brk = g_cc_nbrk;
        int saved_cont = g_cc_cont_target;
        int body_addr = g_cc_base_addr + g_cc_len;
        g_cc_cont_target = body_addr;
        cc_stmt();
        cc_expect(MT_WHILE);
        cc_expect(MT_LPAREN);
        cc_expr();
        cc_expect(MT_RPAREN);
        cc_expect(MT_SEMI);
        cc_swi1(0, 0, 1, MX_RC, MX_RA);
        cc_swi0(0, 0, 0, MX_RA, body_addr);
        int patch_exit = cc_swi0(0, 0, 0, MX_RB, 0);
        cc_swi1(0, 0, 1, MX_IP, MX_SW);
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
        if (g_cc_tok != MT_RPAREN) cc_expr();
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
    if (g_cc_tok == MT_SWITCH) {
        cc_next();
        cc_expect(MT_LPAREN);
        cc_expr();
        cc_expect(MT_RPAREN);
        cc_push_ra(); /* switch key on top of stack */
        cc_expect(MT_LBRACE);
        int saved_brk = g_cc_nbrk;
        int next_case_patch = -1;
        while (g_cc_tok != MT_RBRACE && g_cc_tok != MT_EOF && !g_cc_err) {
            if (g_cc_tok == MT_CASE) {
                cc_next();
                int cval = g_cc_val;
                if (g_cc_tok == MT_MINUS) { cc_next(); cval = -g_cc_val; }
                cc_expect(MT_NUM);
                cc_expect(MT_COLON);
                if (next_case_patch >= 0) g_cc_out[next_case_patch] = g_cc_base_addr + g_cc_len;
                cc_swi1(0, MX_REL_SP, 1, 16, 0); /* peek switch key */
                cc_imm_reg(17, cval);
                cc_swi1(0, 0, 1, MX_RC, 29);
                int p_hit = cc_swi0(0, 0, 0, MX_RA, 0);
                next_case_patch = cc_swi0(0, 0, 0, MX_RB, 0);
                cc_swi1(0, 0, 1, MX_IP, MX_SW);
                g_cc_out[p_hit] = g_cc_base_addr + g_cc_len;
            } else if (g_cc_tok == MT_DEFAULT) {
                cc_next(); cc_expect(MT_COLON);
                if (next_case_patch >= 0) { g_cc_out[next_case_patch] = g_cc_base_addr + g_cc_len; next_case_patch = -1; }
            } else {
                cc_stmt();
            }
        }
        cc_expect(MT_RBRACE);
        int exit_addr = g_cc_base_addr + g_cc_len;
        if (next_case_patch >= 0) g_cc_out[next_case_patch] = exit_addr;
        while (g_cc_nbrk > saved_brk) g_cc_out[g_cc_brk_slots[--g_cc_nbrk]] = exit_addr;
        cc_swi1(0, MX_REL_SP, 0, MX_SP, 1); /* pop switch key */
        return;
    }
    cc_expr();
    cc_expect(MT_SEMI);
}

static void cc_parse_struct_def(int is_typedef) {
    char sname[16];
    sname[0] = 0;
    if (g_cc_tok == MT_ID) { k_strncpy(sname, g_cc_ident, 16); cc_next(); }
    cc_expect(MT_LBRACE);
    int sidx = g_cc_nstructs;
    if (sidx >= CC_MAX_STRUCTS) { g_cc_err = 1; return; }
    int nf = 0;
    while (g_cc_tok != MT_RBRACE && g_cc_tok != MT_EOF && !g_cc_err) {
        int is_p = 0;
        cc_parse_type(&is_p);
        if (g_cc_tok == MT_ID && nf < CC_MAX_FIELDS) {
            k_strncpy(&g_cc_flds[(sidx * CC_MAX_FIELDS + nf) * 16], g_cc_ident, 16);
            nf++;
            cc_next();
        }
        cc_expect(MT_SEMI);
    }
    cc_expect(MT_RBRACE);
    if (is_typedef && g_cc_tok == MT_ID) { k_strncpy(sname, g_cc_ident, 16); cc_next(); }
    cc_expect(MT_SEMI);
    k_strncpy(&g_cc_snames[sidx * 16], sname, 16);
    g_cc_snfields[sidx] = nf;
    g_cc_nstructs++;
}

static void cc_parse_top(void) {
    if (g_cc_tok == MT_TYPEDEF) {
        cc_next();
        if (g_cc_tok == MT_STRUCT) { cc_next(); cc_parse_struct_def(1); return; }
    }
    if (g_cc_tok == MT_STRUCT) {
        int sp = g_cc_pos;
        cc_next();
        if (g_cc_tok == MT_ID) cc_next();
        if (g_cc_tok == MT_LBRACE) {
            g_cc_pos = sp; g_cc_tok = MT_STRUCT; cc_next();
            cc_parse_struct_def(0);
            return;
        }
        g_cc_pos = sp; g_cc_tok = MT_STRUCT;
    }
    if (g_cc_tok == MT_ENUM) {
        cc_next();
        if (g_cc_tok == MT_ID) cc_next();
        cc_expect(MT_LBRACE);
        int ev = 0;
        while (g_cc_tok != MT_RBRACE && g_cc_tok != MT_EOF) {
            char enm[16];
            k_strncpy(enm, g_cc_ident, 16);
            cc_expect(MT_ID);
            if (g_cc_tok == MT_ASSIGN) { cc_next(); ev = g_cc_val; cc_expect(MT_NUM); }
            cc_add_macro(enm, ev++);
            if (g_cc_tok == MT_COMMA) cc_next();
        }
        cc_expect(MT_RBRACE);
        cc_expect(MT_SEMI);
        return;
    }

    int is_p = 0;
    int st = cc_parse_type(&is_p);
    if (st == -2 || g_cc_tok != MT_ID) { g_cc_err = 1; return; }
    char nm[24];
    k_strncpy(nm, g_cc_ident, 24);
    cc_next();

    /* Global variable / global array / global struct */
    if (g_cc_tok == MT_SEMI || g_cc_tok == MT_LBRACK || g_cc_tok == MT_ASSIGN) {
        int gsz = (!is_p && st >= 0) ? g_cc_snfields[st] : 1;
        if (g_cc_tok == MT_LBRACK) {
            cc_next();
            if (g_cc_tok == MT_NUM) { gsz *= g_cc_val; cc_next(); }
            else gsz = 0;
            cc_expect(MT_RBRACK);
        }
        int init_off = g_cc_nginits;
        int init_cnt = 0;
        if (g_cc_tok == MT_ASSIGN) {
            cc_next();
            if (g_cc_tok == MT_LBRACE) {
                cc_next();
                while (g_cc_tok != MT_RBRACE && g_cc_tok != MT_EOF) {
                    int v = g_cc_val;
                    if (g_cc_tok == MT_MINUS) { cc_next(); v = -g_cc_val; }
                    cc_expect(MT_NUM);
                    if (g_cc_nginits < 64) { g_cc_ginits[g_cc_nginits++] = v; init_cnt++; }
                    if (g_cc_tok == MT_COMMA) cc_next();
                }
                cc_expect(MT_RBRACE);
                if (gsz == 0) gsz = init_cnt;
            } else {
                int v = g_cc_val;
                if (g_cc_tok == MT_MINUS) { cc_next(); v = -g_cc_val; }
                cc_expect(MT_NUM);
                if (g_cc_nginits < 64) { g_cc_ginits[g_cc_nginits++] = v; init_cnt++; }
            }
        }
        cc_expect(MT_SEMI);
        if (g_cc_nglobals < CC_MAX_GLOBALS) {
            k_strncpy(&g_cc_gnames[g_cc_nglobals * 16], nm, 16);
            g_cc_gsizes[g_cc_nglobals]    = gsz > 0 ? gsz : 1;
            g_cc_gstype[g_cc_nglobals]    = st;
            g_cc_ginit_off[g_cc_nglobals] = init_off;
            g_cc_ginit_cnt[g_cc_nglobals] = init_cnt;
            g_cc_nglobals++;
        } else g_cc_err = 1;
        return;
    }

    /* Function definition */
    cc_expect(MT_LPAREN);
    char pnames[64];
    int  pstypes[4];
    int  nparams = 0;
    if (g_cc_tok != MT_RPAREN) {
        if (g_cc_tok == MT_VOID) { cc_next(); }
        else {
            while (1) {
                int pp = 0;
                int pst = cc_parse_type(&pp);
                if (g_cc_tok == MT_ID && nparams < 4) {
                    k_strncpy(&pnames[nparams * 16], g_cc_ident, 16);
                    pstypes[nparams] = pst;
                    nparams++;
                    cc_next();
                } else { g_cc_err = 1; break; }
                if (g_cc_tok == MT_COMMA) cc_next();
                else break;
            }
        }
    }
    cc_expect(MT_RPAREN);
    if (g_cc_tok == MT_SEMI) { cc_next(); return; } /* forward prototype */

    if (g_cc_nfuncs < CC_MAX_FUNCS) {
        k_strncpy(&g_cc_fnames[g_cc_nfuncs * 16], nm, 16);
        g_cc_foffs[g_cc_nfuncs] = g_cc_len;
        g_cc_nfuncs++;
    } else { g_cc_err = 1; return; }

    g_cc_nvars = 0;
    g_cc_nlocals = 0;
    int p;
    for (p = 0; p < nparams; p++) {
        cc_add_local(&pnames[p * 16], 2 + (nparams - 1 - p), 0, pstypes[p]);
    }

    cc_swi1(0, MX_REL_SP, 0, MX_SP, -1);
    cc_swi1(MX_REL_SP, 0, 1, 0, MX_RP);
    cc_swi1(0, MX_REL_SP, 0, MX_SP, -1);
    cc_swi1(MX_REL_SP, 0, 1, 0, MX_FP);
    cc_swi1(0, 0, 1, MX_FP, MX_SP);
    int sp_patch_idx = g_cc_len;
    cc_w(0); /* reserved for SP-nlocals ~> SP (or no-op) */

    cc_block();

    if (g_cc_nlocals > 0) {
        int saved_len = g_cc_len;
        int saved_opt = g_cc_opt;
        g_cc_len = sp_patch_idx;
        g_cc_opt = 0;
        cc_swi1(0, MX_REL_SP, 0, MX_SP, -g_cc_nlocals);
        g_cc_opt = saved_opt;
        g_cc_len = saved_len;
    } else {
        int saved_len = g_cc_len;
        int saved_opt = g_cc_opt;
        g_cc_len = sp_patch_idx;
        g_cc_opt = 0;
        cc_swi1(0, MX_REL_SP, 0, MX_SP, 0);
        g_cc_opt = saved_opt;
        g_cc_len = saved_len;
    }

    cc_imm_ra(0);
    cc_emit_epilogue();
}

static int maynix_cc_compile(const char *src_text, int out_ino, int opt_lvl) {
    g_cc_out       = g_exec_buf;
    g_cc_cap       = MEXE_MAX_WORDS;
    g_cc_len       = 0;
    g_cc_err       = 0;
    g_cc_opt       = opt_lvl;
    g_cc_is64      = hw_is_64bit();
#ifndef MAYNIX_HOST
    g_cc_base_addr = (int)g_exec_buf;
#endif
    g_cc_nmacros   = 0;
    g_cc_nstructs  = 0;
    g_cc_nfuncs    = 0;
    g_cc_ncpatches = 0;
    g_cc_nglobals  = 0;
    g_cc_ngpatches = 0;
    g_cc_nginits   = 0;
    g_cc_nstrs     = 0;
    g_cc_str_len   = 0;
    g_cc_nbrk      = 0;

    /* Run preprocessor into SHRAM Bank 1 (CC_PP_BASE) */
    g_cc_pp_len = 0;
    cc_preprocess_str(src_text, 0);
    poke(CC_PP_BASE + g_cc_pp_len, 0);

    g_cc_pos = 0;
    cc_next();
    while (g_cc_tok != MT_EOF && !g_cc_err) cc_parse_top();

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
                found = g_cc_foffs[j]; break;
            }
        }
        if (found < 0) g_cc_err = 1;
        else g_cc_out[g_cc_cpatch_slot[i]] = g_cc_base_addr + found;
    }

    for (i = 0; i < g_cc_nglobals; i++) {
        g_cc_goffs[i] = g_cc_len;
        for (j = 0; j < g_cc_gsizes[i]; j++) {
            int iv = (j < g_cc_ginit_cnt[i]) ? g_cc_ginits[g_cc_ginit_off[i] + j] : 0;
            cc_w(iv);
        }
    }
    for (i = 0; i < g_cc_ngpatches; i++) {
        g_cc_out[g_cc_gpatch_slot[i]] = g_cc_base_addr + g_cc_goffs[g_cc_gpatch_idx[i]];
    }

    int str_base = g_cc_len;
    for (i = 0; i < g_cc_str_len; i++) cc_w(g_cc_str_pool[i]);
    for (i = 0; i < g_cc_nstrs; i++) {
        g_cc_out[g_cc_str_patch[i]] = g_cc_base_addr + str_base + g_cc_str_off[i];
    }

    if (g_cc_err) return -1;

    /* Write MEXE header + payload into output buffer / banked MFS slot */
    CC_WORD *img = mfs_slot_ptr(g_inodes[out_ino].slot);
    img[0] = MEXE_MAGIC;
    img[1] = g_cc_is64 ? 64 : 32;
    img[2] = main_off;
    img[3] = g_cc_len;
    for (i = 0; i < g_cc_len; i++) img[MEXE_HDR_WORDS + i] = g_cc_out[i];
    g_inodes[out_ino].size = MEXE_HDR_WORDS + g_cc_len;
    return g_inodes[out_ino].size;
}

#endif
