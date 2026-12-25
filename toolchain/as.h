#ifndef MAYNIX_AS_H
#define MAYNIX_AS_H

#include "cc.h"

/* ============================================================================
 * MAYNIX Self-Hosting 2-Pass Native Assembler (`as <src.s> [-o <out>]`)
 *   Links directly to g_exec_buf[] and writes MEXE64 / MEXE32 into MFS.
 *   Mnemonics:
 *     label:                define label
 *     .word val             emit raw data word
 *     MOV  dst src          move imm or reg to reg (RA, RB, RC, SP, FP, RP)
 *     ADD / SUB / MUL / AND / OR / XOR / SHL / SHR dst src
 *     PUSH reg/imm          push onto stack
 *     POP  reg              pop from stack
 *     JMP  label            unconditional jump
 *     JZ / JNZ reg label    conditional jump on reg == 0 / != 0
 *     CALL label            call subroutine
 *     SYSCALL num           kernel syscall(num, RA, RB, RC)
 *     RET                   return (#RP ~> IP)
 * ============================================================================ */

#define AS_MAX_LABELS 24
char g_as_lnames[384]; /* 24 * 16 */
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

static void as_pass(const char *src, int pass, int base_addr) {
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
                g_as_laddrs[g_as_nlabels] = base_addr + g_cc_len;
                g_as_nlabels++;
            }
            as_skip_line(src, &pos);
            continue;
        }
        if (k_strcmp(op, ".word") == 0) {
            as_next_tok(src, &pos, a1);
            cc_w(k_atoi(a1));
        } else if (k_strcmp(op, "RET") == 0) {
            cc_swi1(0, 0, 1, MX_IP, MX_RP);
        } else if (k_strcmp(op, "PUSH") == 0) {
            as_next_tok(src, &pos, a1);
            int rs = as_reg_id(a1);
            cc_swi1(0, MX_REL_SP, 0, MX_SP, -1);
            if (rs >= 0) cc_swi1(MX_REL_SP, 0, 1, 0, rs);
            else         cc_swi1(MX_REL_SP, 0, 0, 0, k_atoi(a1));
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
            else         cc_imm_reg(rd, k_atoi(a2));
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
            else         cc_imm_reg(17, k_atoi(a2));
            cc_swi1(0, 0, 1, rd, alu);
        } else if (k_strcmp(op, "JMP") == 0 || k_strcmp(op, "CALL") == 0) {
            as_next_tok(src, &pos, a1);
            int tgt = (pass == 1) ? as_find_label(a1) : 0;
            if (pass == 1 && tgt < 0) { g_cc_err = 1; break; }
            cc_swi0(0, 0, 0, MX_IP, tgt);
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
            int num = k_atoi(a1);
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

    int base_addr = (int)g_exec_buf;
    as_pass(src_text, 0, base_addr);
    if (!g_cc_err) as_pass(src_text, 1, base_addr);
    if (g_cc_err) return -1;

    int *img = mfs_slot_ptr(g_inodes[out_ino].slot);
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
