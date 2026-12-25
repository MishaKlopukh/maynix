/* ============================================================================
 * as_host.c — Host Driver for MAYNIX's Unified On-Chip Assembler (as.h)
 *   Includes the EXACT SAME `toolchain/as.h` that runs inside MAYNIX!
 *   Assembles MAYN assembly into bit-for-bit identical MEXE64 / MEXE32 binaries.
 *
 *   Usage: as_host [-64|-32] [--base addr] -o out.mexe in.s
 * ============================================================================ */

#define MAYNIX_HOST
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SHRAM_BASE          0x10000
#define MAYNIX_ABI_SYS_ADDR (SHRAM_BASE + 0x0011)
#define MFS_DATA_CAP        512

typedef struct {
    int used;
    int type;
    int size;
    int slot;
} host_inode_t;

static int64_t g_host_pp[4096];
static int64_t g_host_img[4096];
static int64_t g_exec_buf[4096];
static int     g_host_is64 = 1;
static host_inode_t g_inodes[4];
static int g_cwd = 0;

static int hw_is_64bit(void) { return g_host_is64; }
static int64_t peek(int addr) { return g_host_pp[addr - (SHRAM_BASE + 0x1000)]; }
static void poke(int addr, int64_t val) { g_host_pp[addr - (SHRAM_BASE + 0x1000)] = val; }
static int64_t *mfs_slot_ptr(int slot) { (void)slot; return g_host_img; }
static int mfs_resolve(int d, const char *p) { (void)d; (void)p; return -1; }

#include "as.h"

static void write_be(FILE *f, uint64_t v, int is64) {
    uint8_t b[8];
    int n = is64 ? 8 : 4;
    for (int i = n - 1; i >= 0; i--) { b[i] = (uint8_t)(v & 0xFF); v >>= 8; }
    fwrite(b, 1, (size_t)n, f);
}

int main(int argc, char **argv) {
    const char *in_path = NULL;
    const char *out_path = NULL;
    g_cc_base_addr = 0x1000;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-64") == 0) g_host_is64 = 1;
        else if (strcmp(argv[i], "-32") == 0) g_host_is64 = 0;
        else if (strcmp(argv[i], "--base") == 0 && i + 1 < argc) g_cc_base_addr = (int)strtol(argv[++i], NULL, 0);
        else if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) out_path = argv[++i];
        else in_path = argv[i];
    }
    if (!in_path || !out_path) {
        fprintf(stderr, "Usage: %s [-64|-32] -o out.mexe in.s\n", argv[0]);
        return 1;
    }

    FILE *f = fopen(in_path, "rb");
    if (!f) { perror(in_path); return 1; }
    char src[4096];
    size_t n = fread(src, 1, sizeof(src) - 1, f);
    src[n] = 0;
    fclose(f);

    g_inodes[1].used = 1;
    g_inodes[1].type = 4;
    g_inodes[1].slot = 1;

    int words = maynix_as_assemble(src, 1);
    if (words < 0) {
        fprintf(stderr, "as_host: assemble error in %s\n", in_path);
        return 1;
    }

    FILE *out = fopen(out_path, "wb");
    if (!out) { perror(out_path); return 1; }
    for (int i = 0; i < words; i++) write_be(out, (uint64_t)g_host_img[i], g_host_is64);
    fclose(out);
    printf("as_host: %s -> %s (%dw MEXE%d)\n", in_path, out_path, words, g_host_is64 ? 64 : 32);
    return 0;
}
