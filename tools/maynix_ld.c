/* ============================================================================
 * maynix_ld — MAYNIX Relocatable Object Linker (MOBJ -> MEXE / flat BIN)
 *
 *   Links one or more MOBJ (.mo) or MAYN assembly (.masm) modules together:
 *     - Concatenates .text/.data sections from all input objects
 *     - Builds global symbol table across all modules
 *     - Resolves cross-module external symbol relocations to target --base addr
 *     - Emits either a flat binary (-f bin) or a MAYNIX MEXE executable (-f mexe)
 *
 *   Usage:
 *     maynix_ld <-64|-32> [--base 0xADDR] [--entry sym] [-f mexe|bin] -o out in1.mo in2.mo ...
 * ============================================================================ */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MOBJ_MAGIC 0x4D4F424AULL
#define MEXE_MAGIC 0x4D455845ULL
#define MAX_SYMS   256
#define MAX_RELOCS 512
#define MAX_WORDS  16384

typedef struct {
    char     name[32];
    uint64_t addr;
} sym_t;

typedef struct {
    char     name[32];
    uint64_t patch_idx;
} reloc_t;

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

static void read_name(FILE *f, int is64, char out[32]) {
    memset(out, 0, 32);
    for (int i = 0; i < 4; i++) {
        uint64_t w = read_be(f, is64);
        out[i * 4 + 0] = (char)((w >> 24) & 0xFF);
        out[i * 4 + 1] = (char)((w >> 16) & 0xFF);
        out[i * 4 + 2] = (char)((w >> 8)  & 0xFF);
        out[i * 4 + 3] = (char)(w & 0xFF);
    }
    out[16] = 0;
}

int main(int argc, char **argv) {
    int is64 = 1;
    int fmt_mexe = 1;
    uint64_t base_addr = 0;
    const char *entry_sym = "main";
    const char *out_path = NULL;
    const char *inputs[32];
    int n_inputs = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-64") == 0) is64 = 1;
        else if (strcmp(argv[i], "-32") == 0) is64 = 0;
        else if (strcmp(argv[i], "--base") == 0 && i + 1 < argc) base_addr = strtoull(argv[++i], NULL, 0);
        else if (strcmp(argv[i], "--entry") == 0 && i + 1 < argc) entry_sym = argv[++i];
        else if (strcmp(argv[i], "-f") == 0 && i + 1 < argc) {
            i++;
            fmt_mexe = (strcmp(argv[i], "mexe") == 0);
        }
        else if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) out_path = argv[++i];
        else if (n_inputs < 32) inputs[n_inputs++] = argv[i];
    }

    if (!out_path || n_inputs == 0) {
        fprintf(stderr, "Usage: %s <-64|-32> [--base addr] [--entry sym] [-f mexe|bin] -o out in1.mo ...\n", argv[0]);
        return 1;
    }

    uint64_t *code = calloc(MAX_WORDS, sizeof(uint64_t));
    sym_t syms[MAX_SYMS];
    reloc_t relocs[MAX_RELOCS];
    size_t n_code = 0, n_syms = 0, n_relocs = 0;

    for (int fidx = 0; fidx < n_inputs; fidx++) {
        FILE *f = fopen(inputs[fidx], "rb");
        if (!f) { perror(inputs[fidx]); return 1; }
        uint64_t magic = read_be(f, is64);
        if (magic != MOBJ_MAGIC) {
            fprintf(stderr, "maynix_ld: %s: not a valid MOBJ object\n", inputs[fidx]);
            fclose(f);
            return 1;
        }
        uint64_t arch = read_be(f, is64);
        if ((int)arch != (is64 ? 64 : 32)) {
            fprintf(stderr, "maynix_ld: %s: arch mismatch (%llu)\n", inputs[fidx], (unsigned long long)arch);
            fclose(f);
            return 1;
        }
        uint64_t obj_code   = read_be(f, is64);
        uint64_t obj_syms   = read_be(f, is64);
        uint64_t obj_relocs = read_be(f, is64);
        (void)read_be(f, is64); /* flags */

        size_t sec_base = n_code;
        if (n_code + obj_code > MAX_WORDS) {
            fprintf(stderr, "maynix_ld: output exceeds MAX_WORDS\n");
            fclose(f);
            return 1;
        }
        for (uint64_t i = 0; i < obj_code; i++) code[n_code++] = read_be(f, is64);
        for (uint64_t i = 0; i < obj_syms; i++) {
            char nm[32];
            read_name(f, is64, nm);
            uint64_t off = read_be(f, is64);
            if (n_syms < MAX_SYMS) {
                strncpy(syms[n_syms].name, nm, 31);
                syms[n_syms].addr = base_addr + sec_base + off;
                n_syms++;
            }
        }
        for (uint64_t i = 0; i < obj_relocs; i++) {
            char nm[32];
            read_name(f, is64, nm);
            uint64_t pidx = read_be(f, is64);
            if (n_relocs < MAX_RELOCS) {
                strncpy(relocs[n_relocs].name, nm, 31);
                relocs[n_relocs].patch_idx = sec_base + pidx;
                n_relocs++;
            }
        }
        fclose(f);
    }

    /* Resolve relocations */
    for (size_t r = 0; r < n_relocs; r++) {
        int found = -1;
        for (size_t s = 0; s < n_syms; s++) {
            if (strcmp(relocs[r].name, syms[s].name) == 0) { found = (int)s; break; }
        }
        if (found < 0) {
            fprintf(stderr, "maynix_ld: undefined symbol '%s'\n", relocs[r].name);
            return 1;
        }
        code[relocs[r].patch_idx] = syms[found].addr;
    }

    /* Locate entry offset */
    uint64_t entry_off = 0;
    for (size_t s = 0; s < n_syms; s++) {
        if (strcmp(syms[s].name, entry_sym) == 0) {
            entry_off = syms[s].addr - base_addr;
            break;
        }
    }

    FILE *out = fopen(out_path, "wb");
    if (!out) { perror(out_path); return 1; }
    if (fmt_mexe) {
        write_be(out, MEXE_MAGIC, is64);
        write_be(out, is64 ? 64 : 32, is64);
        write_be(out, entry_off, is64);
        write_be(out, n_code, is64);
    }
    for (size_t i = 0; i < n_code; i++) write_be(out, code[i], is64);
    fclose(out);
    free(code);

    printf("maynix_ld: linked %d objects -> %s (%zuw %s, %zu syms, %zu relocs, entry=+%llu)\n",
           n_inputs, out_path, n_code, fmt_mexe ? (is64 ? "MEXE64" : "MEXE32") : "BIN",
           n_syms, n_relocs, (unsigned long long)entry_off);
    return 0;
}
