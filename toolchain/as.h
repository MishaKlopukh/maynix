#ifndef MAYNIX_AS_H
#define MAYNIX_AS_H

#include "cc.h"

/* ============================================================================
 * MAYNIX Self-Hosting Full 2-Pass Native Assembler (`as <src.s> [-o <out>]`)
 *   Supports BOTH native MAYN `src ~> dst` move syntax AND mnemonics!
 *
 *   Directives:
 *     label:                define label
 *     .const NAME VAL       define integer/hex constant
 *     .word VAL             emit data word
 *     .space N              emit N zero words
 *   Native MAYN Move Syntax:
 *     src ~> dst            supports literals, #addr/#reg, reg+imm, reg-imm,
 *                           labels, .const symbols, hex (0x..), chars ('A')
 *   Mnemonics:
 *     MOV, ADD, SUB, MUL, AND, OR, XOR, SHL, SHR, PUSH, POP,
 *     JMP, JZ, JNZ, CALL, SYSCALL, RET
 * ============================================================================ */

#define AS_MAX_LABELS 32
char g_as_lnames[512]; /* 32 * 16 */
int  g_as_laddrs[AS_MAX_LABELS];
int  g_as_nlabels;

static int as_reg_id(const char *s) {
    if (k_strcmp(s, "IP") == 0) return MX_IP;
    if (k_strcmp(s, "RP") == 0) return MX_RP;
    if (k_strcmp(s, "SP") == 0) return MX_SP;
    if (k_strcmp(s, "FP") == 0) return MX_FP;
    if (k_strcmp(s, "RA") == 0) return MX_RA;
    if (k_strcmp(s, "RB") == 0) return MX_RB;
    if (k_strcmp(s, "RC") == 0) return MX_RC;
    if (k_strcmp(s, "SW") == 0) return MX_SW;
    return -1;
}

static int as_find_label(const char *nm) {
    int i;
    for (i = 0; i < g_as_nlabels; i++) {
        if (k_strcmp(&g_as_lnames[i * 16], nm) == 0) return g_as_laddrs[i];
    }
    return -1;
}

static void as_add_sym(const char *nm, int val) {
    int i;
    for (i = 0; i < g_as_nlabels; i++) {
        if (k_strcmp(&g_as_lnames[i * 16], nm) == 0) { g_as_laddrs[i] = val; return; }
    }
    if (g_as_nlabels < AS_MAX_LABELS) {
        k_strncpy(&g_as_lnames[g_as_nlabels * 16], nm, 16);
        g_as_laddrs[g_as_nlabels] = val;
        g_as_nlabels++;
    }
}

static int as_parse_num(const char *s, int pass, int *ok) {
    *ok = 1;
    if (s[0] == '\'') return s[1];
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        int v = 0, i = 2;
        while (s[i]) {
            char c = s[i++];
            if (c >= '0' && c <= '9') v = v * 16 + (c - '0');
            else if (c >= 'a' && c <= 'f') v = v * 16 + (c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v = v * 16 + (c - 'A' + 10);
            else { *ok = 0; return 0; }
        }
        return v;
    }
    if (k_isdigit(s[0]) || (s[0] == '-' && k_isdigit(s[1]))) return k_atoi(s);
    int r = as_reg_id(s);
    if (r >= 0) return r;
    int lbl = as_find_label(s);
    if (lbl >= 0) return lbl;
    if (pass == 0) return 0;
    *ok = 0;
    return 0;
}

/* Parse a MAYN operand: optional '#', optional 'REG+/-imm' */
static void as_parse_opnd(const char *tok, int pass, int *lit, int *rs, int *val) {
    *lit = 0; *rs = 0; *val = 0;
    const char *p = tok;
    if (*p == '#') { *lit = 1; p++; }
    /* Check REG+off or REG-off */
    if ((p[0] == 'R' || p[0] == 'S' || p[0] == 'F' || p[0] == 'I') &&
        p[1] && (p[2] == '+' || p[2] == '-')) {
        char rn[3];
        rn[0] = p[0]; rn[1] = p[1]; rn[2] = 0;
        int rid = as_reg_id(rn);
        if (rid >= 0) {
            *rs = (~rid) & 7;
            int off = k_atoi(p + 3);
            *val = (p[2] == '-') ? -off : off;
            return;
        }
    }
    int ok = 0;
    *val = as_parse_num(p, pass, &ok);
    if (!ok) g_cc_err = 1;
}

static int as_next_tok(const char *src, int *pos, char *out) {
    while (src[*pos] && (src[*pos] == ' ' || src[*pos] == '\t' || src[*pos] == ',')) (*pos)++;
    if (!src[*pos] || src[*pos] == '\n' || src[*pos] == '\r' || src[*pos] == ';' ||
        (src[*pos] == '/' && src[*pos + 1] == '/')) return 0;
    int n = 0;
    while (src[*pos] && src[*pos] != ' ' && src[*pos] != '\t' &&
           src[*pos] != ',' && src[*pos] != '\n' && src[*pos] != '\r' && src[*pos] != ';') {
        if (n < 23) out[n++] = src[*pos];
        (*pos)++;
    }
    out[n] = 0;
    return 1;
}

static void as_skip_line(const char *src, int *pos) {
    while (src[*pos] && src[*pos] != '\n') (*pos)++;
    if (src[*pos] == '\n') (*pos)++;
}

static void as_pass(const char *src, int pass, int base_addr) {
    int pos = 0;
    g_cc_len = 0;
    while (src[pos] && !g_cc_err) {
        char op[24], a1[24], a2[24];
        if (!as_next_tok(src, &pos, op)) { as_skip_line(src, &pos); continue; }
        int olen = k_strlen(op);
        if (olen > 1 && op[olen - 1] == ':') {
            op[olen - 1] = 0;
            if (pass == 0) as_add_sym(op, base_addr + g_cc_len);
            as_skip_line(src, &pos);
            continue;
        }
        /* Check for native `src ~> dst` syntax */
        int saved_p = pos;
        if (as_next_tok(src, &pos, a1) && k_strcmp(a1, "~>") == 0) {
            if (!as_next_tok(src, &pos, a2)) { g_cc_err = 1; break; }
            int slit = 0, srs = 0, sval = 0;
            int dlit = 0, drs = 0, dval = 0;
            as_parse_opnd(op, pass, &slit, &srs, &sval);
            as_parse_opnd(a2, pass, &dlit, &drs, &dval);
            if (sval >= -2048 && sval <= 2047 && dval >= -2048 && dval <= 2047)
                cc_swi1(drs, srs, slit, dval, sval);
            else
                cc_swi0(drs, srs, slit, dval, sval);
            as_skip_line(src, &pos);
            continue;
        }
        pos = saved_p;

        if (k_strcmp(op, ".const") == 0) {
            as_next_tok(src, &pos, a1);
            as_next_tok(src, &pos, a2);
            int ok = 0;
            int v = as_parse_num(a2, pass, &ok);
            as_add_sym(a1, v);
        } else if (k_strcmp(op, ".word") == 0) {
            as_next_tok(src, &pos, a1);
            int ok = 0;
            cc_w(as_parse_num(a1, pass, &ok));
        } else if (k_strcmp(op, ".space") == 0) {
            as_next_tok(src, &pos, a1);
            int n = k_atoi(a1), k;
            for (k = 0; k < n; k++) cc_w(0);
        } else if (k_strcmp(op, "RET") == 0) {
            cc_swi1(0, 0, 1, MX_IP, MX_RP);
        } else if (k_strcmp(op, "PUSH") == 0) {
            as_next_tok(src, &pos, a1);
            int rs = as_reg_id(a1);
            cc_swi1(0, MX_REL_SP, 0, MX_SP, -1);
            if (rs >= 0) cc_swi1(MX_REL_SP, 0, 1, 0, rs);
            else { int ok = 0; cc_swi1(MX_REL_SP, 0, 0, 0, as_parse_num(a1, pass, &ok)); }
        } else if (k_strcmp(op, "POP") == 0) {
            as_next_tok(src, &pos, a1);
            int rd = as_reg_id(a1);
            if (rd < 0) { g_cc_err = 1; break; }
            cc_pop_reg(rd);
        } else if (k_strcmp(op, "MOV") == 0) {
            as_next_tok(src, &pos, a1);
            as_next_tok(src, &pos, a2);
            int rd = as_reg_id(a1);
            int rs = as_reg_id(a2);
            if (rd < 0) { g_cc_err = 1; break; }
            if (rs >= 0) cc_swi1(0, 0, 1, rd, rs);
            else { int ok = 0; cc_imm_reg(rd, as_parse_num(a2, pass, &ok)); }
        } else if (k_strcmp(op, "ADD") == 0 || k_strcmp(op, "SUB") == 0 ||
                   k_strcmp(op, "MUL") == 0 || k_strcmp(op, "AND") == 0 ||
                   k_strcmp(op, "OR") == 0  || k_strcmp(op, "XOR") == 0 ||
                   k_strcmp(op, "SHL") == 0 || k_strcmp(op, "SHR") == 0) {
            int alu = 20;
            if (k_strcmp(op, "SUB") == 0) alu = 21;
            else if (k_strcmp(op, "MUL") == 0) alu = 22;
            else if (k_strcmp(op, "AND") == 0) alu = 23;
            else if (k_strcmp(op, "OR") == 0)  alu = 24;
            else if (k_strcmp(op, "XOR") == 0) alu = 25;
            else if (k_strcmp(op, "SHL") == 0) alu = 26;
            else if (k_strcmp(op, "SHR") == 0) alu = 28;
            as_next_tok(src, &pos, a1);
            as_next_tok(src, &pos, a2);
            int rd = as_reg_id(a1);
            int rs = as_reg_id(a2);
            if (rd < 0) { g_cc_err = 1; break; }
            cc_swi1(0, 0, 1, 16, rd);
            if (rs >= 0) cc_swi1(0, 0, 1, 17, rs);
            else { int ok = 0; cc_imm_reg(17, as_parse_num(a2, pass, &ok)); }
            cc_swi1(0, 0, 1, rd, alu);
        } else if (k_strcmp(op, "JMP") == 0 || k_strcmp(op, "CALL") == 0) {
            as_next_tok(src, &pos, a1);
            int tgt = (pass == 1) ? as_find_label(a1) : 0;
            if (pass == 1 && tgt < 0) { g_cc_err = 1; break; }
            /* Peephole: skip dead fallthrough JMP to immediately following instruction */
            if (k_strcmp(op, "JMP") == 0 && pass == 1 && tgt == base_addr + g_cc_len + 2) {
                /* no-op jump */
            } else {
                cc_swi0(0, 0, 0, MX_IP, tgt);
            }
        } else if (k_strcmp(op, "JZ") == 0 || k_strcmp(op, "JNZ") == 0) {
            int is_jz = (k_strcmp(op, "JZ") == 0);
            as_next_tok(src, &pos, a1);
            as_next_tok(src, &pos, a2);
            int rr = as_reg_id(a1);
            int tgt = (pass == 1) ? as_find_label(a2) : 0;
            if (rr < 0 || (pass == 1 && tgt < 0)) { g_cc_err = 1; break; }
            cc_swi1(0, 0, 1, MX_RC, rr);
            int fall = base_addr + g_cc_len + 5;
            cc_swi0(0, 0, 0, MX_RA, is_jz ? fall : tgt);
            cc_swi0(0, 0, 0, MX_RB, is_jz ? tgt : fall);
            cc_swi1(0, 0, 1, MX_IP, MX_SW);
        } else if (k_strcmp(op, "SYSCALL") == 0) {
            as_next_tok(src, &pos, a1);
            int ok = 0;
            int num = as_parse_num(a1, pass, &ok);
            cc_swi1(0, MX_REL_SP, 0, MX_SP, -1);
            cc_swi1(MX_REL_SP, 0, 1, 0, MX_RP);
            cc_swi1(0, MX_REL_SP, 0, MX_SP, -1);
            cc_swi1(MX_REL_SP, 0, 0, 0, num);
            cc_push_ra();
            cc_swi1(0, MX_REL_SP, 0, MX_SP, -1);
            cc_swi1(MX_REL_SP, 0, 1, 0, MX_RB);
            cc_swi1(0, MX_REL_SP, 0, MX_SP, -1);
            cc_swi1(MX_REL_SP, 0, 1, 0, MX_RC);
            cc_emit_syscall_call();
            cc_pop_reg(MX_RP);
        } else {
            g_cc_err = 1;
            break;
        }
        as_skip_line(src, &pos);
    }
}

static int maynix_as_assemble(const char *src_text, int out_ino) {
    g_cc_out  = g_exec_buf;
    g_cc_cap  = MEXE_MAX_WORDS;
    g_cc_err  = 0;
    g_cc_is64 = hw_is_64bit();
    g_as_nlabels = 0;

#ifndef MAYNIX_HOST
    int base_addr = (int)g_exec_buf;
#else
    int base_addr = g_cc_base_addr;
#endif
    as_pass(src_text, 0, base_addr);
    if (!g_cc_err) as_pass(src_text, 1, base_addr);
    if (g_cc_err) return -1;

    CC_WORD *img = mfs_slot_ptr(g_inodes[out_ino].slot);
    img[0] = MEXE_MAGIC;
    img[1] = g_cc_is64 ? 64 : 32;
    img[2] = 0;
    img[3] = g_cc_len;
    int i;
    for (i = 0; i < g_cc_len; i++) img[MEXE_HDR_WORDS + i] = g_cc_out[i];
    g_inodes[out_ino].size = MEXE_HDR_WORDS + g_cc_len;
    return g_inodes[out_ino].size;
}

#endif
