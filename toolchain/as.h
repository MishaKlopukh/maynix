#ifndef MAYNIX_AS_H
#define MAYNIX_AS_H

#include "cc.h"

/* ============================================================================
 * MAYNIX Self-Hosting On-Chip Native Assembler (`as`)
 *   Assembles MAYN assembly from MFS directly into a native 64b/32b MEXE
 *   binary (`as /src/add.s -o /bin/add`).
 *
 *   Supported mnemonics:
 *     label:                define label
 *     MOV  dst src          move imm or reg to reg (RA, RB, RC)
 *     ADD  dst src          dst = dst + (imm or reg)
 *     SUB  dst src          dst = dst - (imm or reg)
 *     MUL  dst src          dst = dst * (imm or reg)
 *     AND / OR / XOR d s    bitwise ops
 *     JMP  label            unconditional jump
 *     SYSCALL num           call kernel syscall(num, RA, RB, RC)
 *     RET                   return to caller (#RP ~> IP)
 * ============================================================================ */

#define AS_MAX_LABELS 16
char g_as_lnames[256]; /* 16 * 16 */
int  g_as_laddrs[AS_MAX_LABELS];
int  g_as_nlabels;

static int as_reg_id(const char *s) {
    if (k_strcmp(s, "RA") == 0) return MX_RA;
    if (k_strcmp(s, "RB") == 0) return MX_RB;
    if (k_strcmp(s, "RC") == 0) return MX_RC;
    if (k_strcmp(s, "SP") == 0) return MX_SP;
    if (k_strcmp(s, "FP") == 0) return MX_FP;
    if (k_strcmp(s, "RP") == 0) return MX_RP;
    return -1;
}

static int as_find_label(const char *nm) {
    int i;
    for (i = 0; i < g_as_nlabels; i++) {
        if (k_strcmp(&g_as_lnames[i * 16], nm) == 0) return g_as_laddrs[i];
    }
    return -1;
}

static int as_next_tok(const char *src, int *pos, char *out) {
    while (src[*pos] && (src[*pos] == ' ' || src[*pos] == '\t' || src[*pos] == ',')) (*pos)++;
    if (!src[*pos] || src[*pos] == '\n' || src[*pos] == '\r' || src[*pos] == ';') return 0;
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

static void as_pass(const char *src, int pass, int *code_base) {
    int pos = 0;
    g_cc_len = 0;
    while (src[pos] && !g_cc_err) {
        char op[24];
        char a1[24];
        char a2[24];
        if (!as_next_tok(src, &pos, op)) { as_skip_line(src, &pos); continue; }
        int olen = k_strlen(op);
        if (olen > 1 && op[olen - 1] == ':') {
            op[olen - 1] = 0;
            if (pass == 0 && g_as_nlabels < AS_MAX_LABELS) {
                k_strncpy(&g_as_lnames[g_as_nlabels * 16], op, 16);
                g_as_laddrs[g_as_nlabels] = (int)(code_base + g_cc_len);
                g_as_nlabels++;
            }
            as_skip_line(src, &pos);
            continue;
        }
        if (k_strcmp(op, "RET") == 0) {
            cc_swi1(0, 0, 1, MX_IP, MX_RP);
        } else if (k_strcmp(op, "MOV") == 0) {
            as_next_tok(src, &pos, a1);
            as_next_tok(src, &pos, a2);
            int rd = as_reg_id(a1);
            int rs = as_reg_id(a2);
            if (rd < 0) { g_cc_err = 1; break; }
            if (rs >= 0) cc_swi1(0, 0, 1, rd, rs);
            else {
                int v = k_atoi(a2);
                if (v >= -2048 && v <= 2047) cc_swi1(0, 0, 0, rd, v);
                else                         cc_swi0(0, 0, 0, rd, v);
            }
        } else if (k_strcmp(op, "ADD") == 0 || k_strcmp(op, "SUB") == 0 ||
                   k_strcmp(op, "MUL") == 0 || k_strcmp(op, "AND") == 0 ||
                   k_strcmp(op, "OR") == 0  || k_strcmp(op, "XOR") == 0) {
            int alu = 20;
            if (k_strcmp(op, "SUB") == 0) alu = 21;
            else if (k_strcmp(op, "MUL") == 0) alu = 22;
            else if (k_strcmp(op, "AND") == 0) alu = 23;
            else if (k_strcmp(op, "OR") == 0)  alu = 24;
            else if (k_strcmp(op, "XOR") == 0) alu = 25;
            as_next_tok(src, &pos, a1);
            as_next_tok(src, &pos, a2);
            int rd = as_reg_id(a1);
            int rs = as_reg_id(a2);
            if (rd < 0) { g_cc_err = 1; break; }
            cc_swi1(0, 0, 1, 16, rd);
            if (rs >= 0) cc_swi1(0, 0, 1, 17, rs);
            else {
                int v = k_atoi(a2);
                if (v >= -2048 && v <= 2047) cc_swi1(0, 0, 0, 17, v);
                else                         cc_swi0(0, 0, 0, 17, v);
            }
            cc_swi1(0, 0, 1, rd, alu);
        } else if (k_strcmp(op, "JMP") == 0) {
            as_next_tok(src, &pos, a1);
            int tgt = (pass == 1) ? as_find_label(a1) : 0;
            if (pass == 1 && tgt < 0) { g_cc_err = 1; break; }
            cc_swi0(0, 0, 0, MX_IP, tgt);
        } else if (k_strcmp(op, "SYSCALL") == 0) {
            as_next_tok(src, &pos, a1);
            int num = k_atoi(a1);
            /* Push num, RA, RB, RC; save RP on stack around call */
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
    int *img = mfs_slot_ptr(g_inodes[out_ino].slot);
    g_cc_out  = img + MEXE_HDR_WORDS;
    g_cc_cap  = MFS_DATA_CAP - MEXE_HDR_WORDS;
    g_cc_err  = 0;
    g_cc_is64 = hw_is_64bit();
    g_as_nlabels = 0;

    as_pass(src_text, 0, g_cc_out);
    if (!g_cc_err) as_pass(src_text, 1, g_cc_out);
    if (g_cc_err) return -1;

    img[0] = MEXE_MAGIC;
    img[1] = g_cc_is64 ? 64 : 32;
    img[2] = 0;
    img[3] = g_cc_len;
    g_inodes[out_ino].size = MEXE_HDR_WORDS + g_cc_len;
    return g_inodes[out_ino].size;
}

#endif
