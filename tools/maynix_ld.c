/* ============================================================================
 * maynix_ld — MAYNIX Multi-Object Relocatable Linker (MOBJ v2 -> BIN / MEXE)
 *
 *   Links multiple MOBJ v2 (.mo) relocatable objects into either:
 *     - A bootable flat MAYN binary (-f bin --org 0x40 --entry _start)
 *     - A MAYNIX MEXE user executable (-f mexe --base 0xADDR --entry fn_main)
 *
 *   Compiles BOTH on host (Clang/GCC) AND natively for MAYN64 / MAYN32
 *   (`ld_native64.bin` / `ld_native32.bin` via `#ifdef __MAYN__`)!
 * ============================================================================ */

#ifndef __MAYN__
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#else
#define CC_HEAP_BASE 0x2400
#include "../include/libc/selfhost.h"
#endif

#define MOBJ_MAGIC      0x4D4F424A
#define MEXE_MAGIC      0x4D455845
#define MEXE_MAGIC_SH   0x4D455832
#define MEXE_MAGIC_RES  0x4D585232
#define MEXE_RES_HDR_WORDS 8
#define MEXE_RES_REQ_WORDS 7
#define MEXE_RES_MAX_REQS  4
#define RELOC_ABS_WORD  1
#define RELOC_DWI_DST   2
#define RELOC_SWI64_SRC 3
#define RELOC_SWI64_DST 4

#ifdef __MAYN__
#define MAX_INPUTS     16
#define MAX_SYMS       96
#define MAX_RELOCS     256
#define MAX_WORDS      2048
#define LD_NAME_LEN    36
#else
#define MAX_INPUTS     64
#define MAX_SYMS       2048
#define MAX_RELOCS     32768
#define MAX_WORDS      65536
#define LD_NAME_LEN    64
#endif

typedef struct {
    char     name[LD_NAME_LEN];
    uint64_t addr;
} sym_t;

typedef struct {
    char        name[LD_NAME_LEN];
    size_t      patch_idx;
    size_t      sec_base;
    int         type;
    int64_t     addend;
    const char *src_file;
} reloc_t;

#ifdef __MAYN__
static int g_ld_in_pos = 0;
static int g_ld_out_pos = 0;

static uint64_t read_be(FILE *f, int is64) {
    (void)f; (void)is64;
    return peek(CC_SRC_BASE + g_ld_in_pos++);
}

static void write_be(FILE *f, uint64_t v, int is64) {
    (void)f; (void)is64;
    poke(CC_OUT_BASE + g_ld_out_pos++, v);
}

static int64_t sign_extend(uint64_t v, int is64) {
    (void)is64;
    return v;
}
#else
static uint64_t read_be(FILE *f, int is64) {
    uint8_t b[8] = {0};
    int n = is64 ? 8 : 4;
    if (fread(b, 1, (size_t)n, f) != (size_t)n) return 0;
    uint64_t v = 0;
    for (int i = 0; i < n; i++) v = (v << 8) | b[i];
    return v;
}

static void write_be(FILE *f, uint64_t v, int is64) {
    uint8_t b[8];
    int n = is64 ? 8 : 4;
    for (int i = n - 1; i >= 0; i--) { b[i] = (uint8_t)(v & 0xFF); v >>= 8; }
    fwrite(b, 1, (size_t)n, f);
}

static int64_t sign_extend(uint64_t v, int is64) {
    if (is64) return (int64_t)v;
    return (int64_t)(int32_t)(uint32_t)v;
}
#endif

static void read_name8(FILE *f, int is64, char *out) {
    memset(out, 0, LD_NAME_LEN);
    for (int i = 0; i < 8; i++) {
        uint64_t w = read_be(f, is64);
        out[i * 4 + 0] = (char)((w >> 24) & 0xFF);
        out[i * 4 + 1] = (char)((w >> 16) & 0xFF);
        out[i * 4 + 2] = (char)((w >> 8)  & 0xFF);
        out[i * 4 + 3] = (char)(w & 0xFF);
    }
    out[32] = 0;
}

static uint64_t patch_reloc_word(uint64_t cur, uint64_t target, int rtype, int is64) {
    if (rtype == RELOC_ABS_WORD) {
        if (is64) return target;
        return target & 0xFFFFFFFF;
    }
    if (rtype == RELOC_DWI_DST) {
        if (is64) {
            uint64_t hi = (uint64_t)0xFF << 56;
            uint64_t lo = ((uint64_t)1 << 56) - 1;
            return (cur & hi) | (target & lo);
        }
        return (cur & (0xFF << 24)) | (target & 0xFFFFFF);
    }
    if (rtype == RELOC_SWI64_SRC) {
        uint64_t lo = ((uint64_t)1 << 32) - 1;
        return (cur & (~lo)) | (target & lo);
    }
    if (rtype == RELOC_SWI64_DST) {
        uint64_t lo = ((uint64_t)1 << 32) - 1;
        uint64_t hi = (uint64_t)0xFF << 56;
        return (cur & (hi | lo)) | ((target & 0xFFFFFF) << 32);
    }
    return cur;
}

int main(int argc, char **argv) {
    int is64 = 1;
    int fmt_mexe = 0;
    uint64_t org_addr = 0x40;
    const char *entry_sym = "_start";
    const char *out_path = NULL;
    const char *sym_path = NULL;
    const char *inputs[MAX_INPUTS];
    int n_inputs = 0;
    int resource_reqs[MEXE_RES_MAX_REQS * MEXE_RES_REQ_WORDS];
    int n_resource_reqs = 0;

#if defined(__MAYN__) && !defined(__MAYN_MEX2__)
    (void)argc; (void)argv; (void)out_path; (void)sym_path;
    sh_libc_init();
    for (;;) {
        int magic = peek(CC_IPC_BASE);
        if (magic == 0xDEAD) halt();
        if (magic != LD_IPC_MAGIC) continue;
        sh_heap_reset();
        g_ld_in_pos = 0;
        g_ld_out_pos = 0;
        is64      = (peek(CC_IPC_BASE + 2) == 64) ? 1 : 0;
        n_inputs  = peek(CC_IPC_BASE + 3);
        fmt_mexe  = peek(CC_IPC_BASE + 5);
        org_addr  = (uint64_t)peek(CC_IPC_BASE + 6);
        entry_sym = fmt_mexe ? "_mexe_entry" : "_start";
        for (int i = 0; i < n_inputs && i < MAX_INPUTS; i++) inputs[i] = "<mobj>";
#else
#ifdef __MAYN_MEX2__
    sh_libc_init();
    argc = sh_sys3(24, 0, 0, 0);
    char *mex_av[16];
    for (int i = 0; i < argc && i < 16; i++) mex_av[i] = (char *)sh_sys3(25, i, 0, 0);
    argv = mex_av;
#endif
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-64") == 0) is64 = 1;
        else if (strcmp(argv[i], "-32") == 0) is64 = 0;
        else if ((strcmp(argv[i], "--base") == 0 || strcmp(argv[i], "--org") == 0) && i + 1 < argc)
            org_addr = strtoull(argv[++i], NULL, 0);
        else if (strcmp(argv[i], "--entry") == 0 && i + 1 < argc) entry_sym = argv[++i];
        else if (strcmp(argv[i], "-f") == 0 && i + 1 < argc) {
            i++;
            fmt_mexe = (strcmp(argv[i], "mexe") == 0);
        }
        else if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) out_path = argv[++i];
        else if (strcmp(argv[i], "-s") == 0 && i + 1 < argc) sym_path = argv[++i];
        else if (strcmp(argv[i], "--require") == 0 && i + 1 < argc) {
            int *r;
            if (n_resource_reqs >= MEXE_RES_MAX_REQS) {
                fprintf(stderr, "maynix_ld: at most %d resource requirements are supported\n", MEXE_RES_MAX_REQS);
                return 1;
            }
            r = &resource_reqs[n_resource_reqs * MEXE_RES_REQ_WORDS];
            if (sscanf(argv[++i], "%i,%i,%i,%i,%i,%i,%i",
                       &r[0], &r[1], &r[2], &r[3], &r[4], &r[5], &r[6]) != 7) {
                fprintf(stderr, "maynix_ld: --require expects class,min,preferred,max,window,flags,caps\n");
                return 1;
            }
            n_resource_reqs++;
        }
        else if (n_inputs < MAX_INPUTS) inputs[n_inputs++] = argv[i];
    }

    if (!out_path || n_inputs == 0) {
        fprintf(stderr, "Usage: %s [-64|-32] [--org addr] [--entry sym] [-f bin|mexe] [--require c,min,pref,max,win,flags,caps] [-s sym] -o out in1.mo ...\n", argv[0]);
        return 1;
    }
#endif

    uint64_t *code   = calloc(MAX_WORDS, sizeof(uint64_t));
    sym_t    *syms   = calloc(MAX_SYMS, sizeof(sym_t));
    reloc_t  *relocs = calloc(MAX_RELOCS, sizeof(reloc_t));
    size_t n_code = 0, n_syms = 0, n_relocs = 0;
    int err = (!code || !syms || !relocs) ? 1 : 0;

    for (int fidx = 0; fidx < n_inputs && !err; fidx++) {
#ifdef __MAYN__
        FILE *f = (FILE *)0;
#else
        FILE *f = fopen(inputs[fidx], "rb");
        if (!f) { perror(inputs[fidx]); return 1; }
#endif
        uint64_t magic = read_be(f, is64);
        if (magic != MOBJ_MAGIC) {
            fprintf(stderr, "maynix_ld: %s: not a valid MOBJ object\n", inputs[fidx]);
            err = 1;
        }
        uint64_t arch = err ? 0 : read_be(f, is64);
        if (!err && (int)arch != (is64 ? 64 : 32)) {
            fprintf(stderr, "maynix_ld: %s: arch mismatch (%d)\n", inputs[fidx], (int)arch);
            err = 1;
        }
        uint64_t obj_code   = err ? 0 : read_be(f, is64);
        uint64_t obj_syms   = err ? 0 : read_be(f, is64);
        uint64_t obj_relocs = err ? 0 : read_be(f, is64);
        uint64_t obj_ver    = err ? 0 : read_be(f, is64);
        if (!err && obj_ver != 2) {
            fprintf(stderr, "maynix_ld: %s: expected MOBJ v2\n", inputs[fidx]);
            err = 1;
        }

        size_t sec_base = n_code;
        if (!err && n_code + obj_code > MAX_WORDS) {
            fprintf(stderr, "maynix_ld: linked output exceeds %d words\n", MAX_WORDS);
            err = 1;
        }
        for (uint64_t i = 0; !err && i < obj_code; i++) code[n_code++] = read_be(f, is64);

        for (uint64_t i = 0; !err && i < obj_syms; i++) {
            char nm[LD_NAME_LEN];
            read_name8(f, is64, nm);
            uint64_t off = read_be(f, is64);
            for (size_t s = 0; s < n_syms; s++) {
                if (strcmp(syms[s].name, nm) == 0) {
                    fprintf(stderr, "maynix_ld: duplicate symbol '%s'\n", nm);
                    err = 1; break;
                }
            }
            if (!err && n_syms >= MAX_SYMS) { fprintf(stderr, "maynix_ld: too many symbols\n"); err = 1; }
            if (!err) {
                strcpy(syms[n_syms].name, nm);
                syms[n_syms].addr = org_addr + sec_base + off;
                n_syms++;
            }
        }

        for (uint64_t i = 0; !err && i < obj_relocs; i++) {
            char nm[LD_NAME_LEN];
            read_name8(f, is64, nm);
            uint64_t pidx = read_be(f, is64);
            int rtype = (int)read_be(f, is64);
            int64_t addend = sign_extend(read_be(f, is64), is64);
            if (n_relocs >= MAX_RELOCS) { fprintf(stderr, "maynix_ld: too many relocations\n"); err = 1; break; }
            strcpy(relocs[n_relocs].name, nm);
            relocs[n_relocs].patch_idx = sec_base + (size_t)pidx;
            relocs[n_relocs].sec_base  = org_addr + sec_base;
            relocs[n_relocs].type      = rtype;
            relocs[n_relocs].addend    = addend;
            relocs[n_relocs].src_file  = inputs[fidx];
            n_relocs++;
        }
#ifndef __MAYN__
        fclose(f);
#endif
    }

    for (size_t r = 0; !err && r < n_relocs; r++) {
        uint64_t sym_addr = 0;
        if (strcmp(relocs[r].name, ".text") == 0) {
            sym_addr = relocs[r].sec_base;
        } else {
            int found = -1;
            for (size_t s = 0; s < n_syms; s++) {
                if (strcmp(relocs[r].name, syms[s].name) == 0) { found = (int)s; break; }
            }
            if (found < 0) {
                fprintf(stderr, "maynix_ld: undefined symbol '%s'\n", relocs[r].name);
                err = 1; break;
            }
            sym_addr = syms[found].addr;
        }
        uint64_t target = (uint64_t)((int64_t)sym_addr + relocs[r].addend);
        size_t idx = relocs[r].patch_idx;
        if (relocs[r].type < 1 || relocs[r].type > 4) {
            fprintf(stderr, "maynix_ld: unknown reloc type %d\n", relocs[r].type);
            err = 1; break;
        }
        code[idx] = patch_reloc_word(code[idx], target, relocs[r].type, is64);
    }

    uint64_t entry_addr = org_addr;
    if (!err) {
        int entry_found = 0;
        for (size_t s = 0; s < n_syms; s++) {
            if (strcmp(syms[s].name, entry_sym) == 0) {
                entry_addr = syms[s].addr;
                entry_found = 1;
                break;
            }
        }
        if (!entry_found) {
            for (size_t s = 0; s < n_syms; s++) {
                if (strcmp(syms[s].name, "fn_main") == 0) { entry_addr = syms[s].addr; break; }
            }
        }
    }

#if defined(__MAYN__) && !defined(__MAYN_MEX2__)
    if (!err) {
        FILE *out = (FILE *)0;
        if (fmt_mexe) {
            int shram_exec = (org_addr == 0x600000 || org_addr == 0x300000 || org_addr == 0x60000);
            write_be(out, n_resource_reqs ? MEXE_MAGIC_RES : (shram_exec ? MEXE_MAGIC_SH : MEXE_MAGIC), is64);
            write_be(out, is64 ? 64 : 32, is64);
            write_be(out, entry_addr - org_addr, is64);
            write_be(out, n_code, is64);
            if (n_resource_reqs) {
                write_be(out, MEXE_RES_HDR_WORDS + n_resource_reqs * MEXE_RES_REQ_WORDS, is64);
                write_be(out, n_resource_reqs, is64);
                write_be(out, MEXE_RES_REQ_WORDS, is64);
                write_be(out, shram_exec ? 1 : 0, is64);
                for (int r = 0; r < n_resource_reqs; r++)
                    for (int w = 0; w < MEXE_RES_REQ_WORDS; w++) write_be(out, resource_reqs[r * MEXE_RES_REQ_WORDS + w], is64);
            }
            for (size_t i = 0; i < n_code; i++) write_be(out, code[i], is64);
        } else {
            if (org_addr > 0) {
                write_be(out, entry_addr, is64);
                for (uint64_t a = 1; a < org_addr; a++) write_be(out, 0, is64);
            }
            for (size_t i = 0; i < n_code; i++) write_be(out, code[i], is64);
        }
        poke(CC_IPC_BASE + 4, g_ld_out_pos);
        poke(CC_IPC_BASE + 1, 0);
    } else {
        poke(CC_IPC_BASE + 1, 1);
    }
    poke(CC_IPC_BASE, 0);
    } /* daemon loop */
    return 0;
#else
    if (err) { free(code); free(syms); free(relocs); return 1; }
    FILE *out = fopen(out_path, "wb");
    if (!out) { perror(out_path); return 1; }
    if (fmt_mexe) {
        int shram_exec = (org_addr == 0x600000 || org_addr == 0x300000 || org_addr == 0x60000);
        write_be(out, n_resource_reqs ? MEXE_MAGIC_RES : (shram_exec ? MEXE_MAGIC_SH : MEXE_MAGIC), is64);
        write_be(out, is64 ? 64 : 32, is64);
        write_be(out, entry_addr - org_addr, is64);
        write_be(out, n_code, is64);
        if (n_resource_reqs) {
            write_be(out, MEXE_RES_HDR_WORDS + n_resource_reqs * MEXE_RES_REQ_WORDS, is64);
            write_be(out, n_resource_reqs, is64);
            write_be(out, MEXE_RES_REQ_WORDS, is64);
            write_be(out, shram_exec ? 1 : 0, is64);
            for (int r = 0; r < n_resource_reqs; r++)
                for (int w = 0; w < MEXE_RES_REQ_WORDS; w++) write_be(out, resource_reqs[r * MEXE_RES_REQ_WORDS + w], is64);
        }
        for (size_t i = 0; i < n_code; i++) write_be(out, code[i], is64);
    } else {
        if (org_addr > 0) {
            write_be(out, entry_addr, is64);
            for (uint64_t a = 1; a < org_addr; a++) write_be(out, 0, is64);
        }
        for (size_t i = 0; i < n_code; i++) write_be(out, code[i], is64);
    }
    fclose(out);

    if (sym_path) {
        FILE *sf = fopen(sym_path, "w");
        if (sf) {
            for (size_t s = 0; s < n_syms; s++) {
                fprintf(sf, "0x%016llx %s\n", (unsigned long long)syms[s].addr, syms[s].name);
            }
            fclose(sf);
        }
    }

    printf("maynix_ld: linked %d objects -> %s (%zuw %s, %zu syms, %zu relocs, entry=0x%llx)\n",
           n_inputs, out_path, n_code + (fmt_mexe ? (n_resource_reqs ? MEXE_RES_HDR_WORDS + n_resource_reqs * MEXE_RES_REQ_WORDS : 4) : (size_t)org_addr),
           fmt_mexe ? (is64 ? "MEXE64" : "MEXE32") : (is64 ? "BIN64" : "BIN32"),
           n_syms, n_relocs, (unsigned long long)entry_addr);

    free(code);
    free(syms);
    free(relocs);
    return 0;
#endif
}
