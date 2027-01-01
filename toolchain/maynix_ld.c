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
#ifndef __MAYN_MEX2__
#define MAYN_SHRAM_DAEMON 1
#endif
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

#ifdef MAYN_SHRAM_DAEMON
#define MAX_INPUTS     16
#define MAX_SYMS       96
#define MAX_RELOCS     256
#define MAX_WORDS      2048
#define LD_NAME_LEN    36
#else
#define MAX_INPUTS     64
#define MAX_SYMS       4096
#define MAX_RELOCS     65536
#define MAX_WORDS      262144
#define LD_NAME_LEN    48
#endif

typedef struct {
    char     name[LD_NAME_LEN];
    uint64_t addr;
    int      next_hash;
} sym_t;

static int ld_sym_hash(const char *s) {
    int h = 5381;
    for (int i = 0; s[i]; i++) h = ((h << 5) + h) ^ (unsigned char)s[i];
    return h & 255;
}

typedef struct {
    char        name[LD_NAME_LEN];
    size_t      patch_idx;
    size_t      sec_base;
    int         type;
    int64_t     addend;
    const char *src_file;
} reloc_t;

#ifdef MAYN_SHRAM_DAEMON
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
#ifdef __MAYN_MEX2__
/* Native-created objects contain one machine word per file cell. Objects
 * installed from the host contain big-endian bytes, one byte per cell. */
static int ld_input_bytes;
static uint64_t read_be(FILE *f, int is64) {
    uint64_t v = 0, cell = 0;
    int i, n = is64 ? 8 : 4;
    if (fread(&cell, 1, 1, f) != 1) return 0;
    if (ld_input_bytes < 0) ld_input_bytes = cell != MOBJ_MAGIC;
    if (!ld_input_bytes) return cell;
    v = cell & 255;
    for (i = 1; i < n; i++) {
        cell = 0;
        if (fread(&cell, 1, 1, f) != 1) return 0;
        v = (v << 8) | (cell & 255);
    }
    return v;
}

static void write_be(FILE *f, uint64_t v, int is64) {
    (void)is64;
    fwrite(&v, 1, 1, f);
}

static int64_t sign_extend(uint64_t v, int is64) {
    (void)is64;
    return (int64_t)v;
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

#ifndef MAYN_SHRAM_DAEMON
/* Determine whether an optional object defines an unresolved symbol. */
static int library_needed(const char *path, int is64, const sym_t *syms,
                          const int *buckets, const reloc_t *relocs, size_t nrelocs) {
    FILE *f = fopen(path, "rb");
    uint64_t magic, arch, ncode, nsyms, nr, ver, i;
    int needed = 0;
    if (!f) { perror(path); return -1; }
#ifdef __MAYN_MEX2__
    ld_input_bytes = -1;
#endif
    magic = read_be(f, is64); arch = read_be(f, is64);
    ncode = read_be(f, is64); nsyms = read_be(f, is64);
    nr = read_be(f, is64); ver = read_be(f, is64);
    (void)nr;
    if (magic != MOBJ_MAGIC || (int)arch != (is64 ? 64 : 32) ||
        (ver & 0xff) != 2 || ncode > MAX_WORDS || nsyms > MAX_SYMS) {
        fprintf(stderr, "maynix_ld: invalid library object '%s'\n", path);
        fclose(f); return -1;
    }
    for (i = 0; i < ncode; i++) (void)read_be(f, is64);
    for (i = 0; i < nsyms; i++) {
        char name[LD_NAME_LEN];
        int defined = 0, j;
        size_t r;
        read_name8(f, is64, name); (void)read_be(f, is64);
        for (j = buckets[ld_sym_hash(name)]; j >= 0; j = syms[j].next_hash)
            if (strcmp(syms[j].name, name) == 0) { defined = 1; break; }
        if (defined) continue;
        for (r = 0; r < nrelocs; r++)
            if (strcmp(relocs[r].name, name) == 0) { needed = 1; break; }
    }
    fclose(f);
    return needed;
}
#endif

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

#ifndef MAYN_SHRAM_DAEMON
static char *ld_strdup(const char *s) {
    int n = 0;
    while (s[n]) n++;
    char *p = (char *)malloc((size_t)(n + 1));
    if (!p) return NULL;
    for (int i = 0; i <= n; i++) p[i] = s[i];
    return p;
}
#endif

int main(int argc, char **argv) {
    int is64 = 1;
    int fmt_mexe = 0;
    uint64_t org_addr = 0x40;
    const char *entry_sym = "_start";
    const char *out_path = NULL;
    const char *sym_path = NULL;
    const char *inputs[MAX_INPUTS];
    int n_inputs = 0;
#ifndef MAYN_SHRAM_DAEMON
    const char *libraries[MAX_INPUTS];
    int library_used[MAX_INPUTS];
    int n_libraries = 0;
#endif
    int resource_reqs[MEXE_RES_MAX_REQS * MEXE_RES_REQ_WORDS];
    int n_resource_reqs = 0;

#ifdef MAYN_SHRAM_DAEMON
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
    int explicit_org = 0, explicit_entry = 0;
#ifdef __MAYN_MEX2__
    sh_libc_init();
    argc = sh_sys3(24, 0, 0, 0);
    char *mex_av[32];
    for (int i = 0; i < argc && i < 32; i++) mex_av[i] = (char *)sh_sys3(25, i, 0, 0);
    argv = mex_av;
#ifdef __MAYN32__
    is64 = 0;
    org_addr = 0x600000;
#else
    is64 = 1;
    org_addr = 0x6000000000000;
#endif
    fmt_mexe = 1;
    entry_sym = "_mexe_entry";
#else
    (void)explicit_org; (void)explicit_entry;
#endif
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-64") == 0) {
            is64 = 1;
#ifdef __MAYN_MEX2__
            if (!explicit_org && fmt_mexe) org_addr = 0x6000000000000;
#endif
        }
        else if (strcmp(argv[i], "-32") == 0) {
            is64 = 0;
#ifdef __MAYN_MEX2__
            if (!explicit_org && fmt_mexe) org_addr = 0x600000;
#endif
        }
        else if ((strcmp(argv[i], "--base") == 0 || strcmp(argv[i], "--org") == 0) && i + 1 < argc) {
            org_addr = strtoull(argv[++i], NULL, 0);
            explicit_org = 1;
        }
        else if (strcmp(argv[i], "--entry") == 0 && i + 1 < argc) {
            entry_sym = argv[++i];
            explicit_entry = 1;
        }
        else if (strcmp(argv[i], "-f") == 0 && i + 1 < argc) {
            i++;
            fmt_mexe = (strcmp(argv[i], "mexe") == 0);
#ifdef __MAYN_MEX2__
            if (!fmt_mexe) {
                if (!explicit_org) org_addr = 0x40;
                if (!explicit_entry) entry_sym = "_start";
            }
#endif
        }
        else if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) out_path = argv[++i];
        else if (strcmp(argv[i], "-s") == 0 && i + 1 < argc) sym_path = argv[++i];
        else if (strcmp(argv[i], "--library") == 0 && i + 1 < argc) {
            if (n_libraries >= MAX_INPUTS) { fprintf(stderr, "maynix_ld: too many library objects\n"); return 1; }
            libraries[n_libraries] = argv[++i];
            library_used[n_libraries++] = 0;
        }
        else if (strcmp(argv[i], "--require") == 0 && i + 1 < argc) {
#ifndef __MAYN__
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
#else
            i++;
#endif
        }
        else if (argv[i][0] == '@' && argv[i][1] != '\0') {
            FILE *lf = fopen(argv[i] + 1, "r");
            if (!lf) {
                fprintf(stderr, "maynix_ld: cannot open response file '%s'\n", argv[i] + 1);
                return 1;
            }
            char tok[256];
            int tlen = 0;
            int ch;
            while ((ch = fgetc(lf)) != EOF) {
                if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
                    if (tlen > 0) {
                        tok[tlen] = '\0';
                        if (n_inputs < MAX_INPUTS) inputs[n_inputs++] = ld_strdup(tok);
                        tlen = 0;
                    }
                } else if (tlen < 255) {
                    tok[tlen++] = (char)ch;
                }
            }
            if (tlen > 0) {
                tok[tlen] = '\0';
                if (n_inputs < MAX_INPUTS) inputs[n_inputs++] = ld_strdup(tok);
            }
            fclose(lf);
        }
        else if (n_inputs < MAX_INPUTS) inputs[n_inputs++] = argv[i];
    }

    if (!out_path || n_inputs == 0) {
        fprintf(stderr, "Usage: %s [-64|-32] [--org addr] [--entry sym] [-f bin|mexe] [--require c,min,pref,max,win,flags,caps] [-s sym] -o out in1.mo ...\n", argv[0]);
        return 1;
    }
#endif

    int sym_buckets[256];
    for (int b = 0; b < 256; b++) sym_buckets[b] = -1;
    size_t cap_code = 256, cap_syms = 64, cap_relocs = 128;
    uint64_t *code   = calloc(cap_code, sizeof(uint64_t));
    sym_t    *syms   = calloc(cap_syms, sizeof(sym_t));
    reloc_t  *relocs = calloc(cap_relocs, sizeof(reloc_t));
    size_t n_code = 0, n_syms = 0, n_relocs = 0;
    int err = (!code || !syms || !relocs) ? 1 : 0;

    for (int fidx = 0; fidx < n_inputs && !err; fidx++) {
#ifdef MAYN_SHRAM_DAEMON
        FILE *f = (FILE *)0;
#else
        FILE *f = fopen(inputs[fidx], "rb");
        if (!f) { perror(inputs[fidx]); return 1; }
#endif
#ifdef __MAYN_MEX2__
        ld_input_bytes = -1;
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
        if (!err && (obj_ver & 0xFF) != 2) {
            fprintf(stderr, "maynix_ld: %s: expected MOBJ v2\n", inputs[fidx]);
            err = 1;
        }

        size_t sec_base = n_code;
        if (!err && n_code + obj_code > MAX_WORDS) {
            fprintf(stderr, "maynix_ld: linked output exceeds %d words\n", MAX_WORDS);
            err = 1;
        }
        if (!err && n_code + (size_t)obj_code > cap_code) {
            while (cap_code < n_code + (size_t)obj_code) cap_code *= 2;
            code = realloc(code, cap_code * sizeof(uint64_t));
            if (!code) { fprintf(stderr, "maynix_ld: out of memory\n"); err = 1; }
        }
        if (!err && n_syms + (size_t)obj_syms > cap_syms) {
            while (cap_syms < n_syms + (size_t)obj_syms) cap_syms *= 2;
            syms = realloc(syms, cap_syms * sizeof(sym_t));
            if (!syms) { fprintf(stderr, "maynix_ld: out of memory\n"); err = 1; }
        }
        if (!err && n_relocs + (size_t)obj_relocs > cap_relocs) {
            while (cap_relocs < n_relocs + (size_t)obj_relocs) cap_relocs *= 2;
            relocs = realloc(relocs, cap_relocs * sizeof(reloc_t));
            if (!relocs) { fprintf(stderr, "maynix_ld: out of memory\n"); err = 1; }
        }
        for (uint64_t i = 0; !err && i < obj_code; i++) code[n_code++] = read_be(f, is64);

        for (uint64_t i = 0; !err && i < obj_syms; i++) {
            char nm[LD_NAME_LEN];
            read_name8(f, is64, nm);
            uint64_t off = read_be(f, is64);
            int hb = ld_sym_hash(nm);
            for (int s = sym_buckets[hb]; s >= 0; s = syms[s].next_hash) {
                if (strcmp(syms[s].name, nm) == 0) {
                    fprintf(stderr, "maynix_ld: duplicate symbol '%s'\n", nm);
                    err = 1; break;
                }
            }
            if (!err && n_syms >= MAX_SYMS) { fprintf(stderr, "maynix_ld: too many symbols\n"); err = 1; }
            if (!err) {
                strcpy(syms[n_syms].name, nm);
                syms[n_syms].addr = org_addr + sec_base + off;
                syms[n_syms].next_hash = sym_buckets[hb];
                sym_buckets[hb] = (int)n_syms;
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
        if (!err && (obj_ver & 0x100)) {
            uint64_t obj_res = read_be(f, is64);
            for (uint64_t i = 0; !err && i < obj_res; i++) {
                int rec[MEXE_RES_REQ_WORDS];
                for (int w = 0; w < MEXE_RES_REQ_WORDS; w++) {
                    rec[w] = (int)read_be(f, is64);
                }
                if (!fmt_mexe) continue;
                int merged = 0;
                for (int j = 0; j < n_resource_reqs; j++) {
                    int *dst = &resource_reqs[j * MEXE_RES_REQ_WORDS];
                    if (dst[0] == rec[0] && dst[5] == rec[5] && dst[6] == rec[6]) {
                        if (rec[1] > dst[1]) dst[1] = rec[1];
                        if (rec[2] > dst[2]) dst[2] = rec[2];
                        if (rec[3] > dst[3]) dst[3] = rec[3];
                        merged = 1;
                        break;
                    }
                }
                if (!merged && n_resource_reqs < MEXE_RES_MAX_REQS) {
                    int *dst = &resource_reqs[n_resource_reqs * MEXE_RES_REQ_WORDS];
                    for (int w = 0; w < MEXE_RES_REQ_WORDS; w++) dst[w] = rec[w];
                    n_resource_reqs++;
                }
            }
        }
#ifndef MAYN_SHRAM_DAEMON
        fclose(f);
        if (!err && fidx + 1 == n_inputs) {
            int lib;
            for (lib = 0; lib < n_libraries; lib++) {
                int needed;
                if (library_used[lib]) continue;
                needed = library_needed(libraries[lib], is64, syms, sym_buckets, relocs, n_relocs);
                if (needed < 0) { err = 1; break; }
                if (needed) {
                    if (n_inputs >= MAX_INPUTS) { fprintf(stderr, "maynix_ld: too many inputs\n"); err = 1; break; }
                    library_used[lib] = 1;
                    inputs[n_inputs++] = libraries[lib];
                    break;
                }
            }
        }
#endif
    }

    for (size_t r = 0; !err && r < n_relocs; r++) {
        uint64_t sym_addr = 0;
        if (strcmp(relocs[r].name, ".text") == 0) {
            sym_addr = relocs[r].sec_base;
        } else {
            int found = -1;
            int hb = ld_sym_hash(relocs[r].name);
            for (int s = sym_buckets[hb]; s >= 0; s = syms[s].next_hash) {
                if (strcmp(relocs[r].name, syms[s].name) == 0) { found = s; break; }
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

#ifdef MAYN_SHRAM_DAEMON
    if (!err) {
        FILE *out = (FILE *)0;
        if (fmt_mexe) {
            int shram_exec = (org_addr == 0x6000000000000 || org_addr == 0x600000);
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
        int shram_exec = (org_addr == 0x6000000000000 || org_addr == 0x600000);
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
