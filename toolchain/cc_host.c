/* ============================================================================
 * cc_host.c — Host Driver for MAYNIX's Unified On-Chip C Compiler (cc.h)
 *   Includes the EXACT SAME `toolchain/cc.h` that runs inside MAYNIX!
 *   Compiles C programs into bit-for-bit identical MEXE64 / MEXE32 binaries.
 *
 *   Usage: cc_host [-64|-32] [-O0|-O2] [-I dir] [--base addr] -o out.mexe in.c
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
static const char *g_inc_dir = "apps";
static host_inode_t g_inodes[4];
static int g_cwd = 0;

static int hw_is_64bit(void) { return g_host_is64; }
static int64_t peek(int addr) { return g_host_pp[addr - (SHRAM_BASE + 0x1000)]; }
static void poke(int addr, int64_t val) { g_host_pp[addr - (SHRAM_BASE + 0x1000)] = val; }

static int64_t *mfs_slot_ptr(int slot) {
    if (slot == 1) return g_host_img;
    return g_host_img + 2048;
}

/* Host #include resolver: maps "/etc/defs.h" -> "<inc_dir>/defs.h" */
static int mfs_resolve(int start_dir, const char *path) {
    (void)start_dir;
    const char *base = strrchr(path, '/');
    const char *leaf = base ? base + 1 : path;
    char full[256];
    snprintf(full, sizeof(full), "%s/%s", g_inc_dir, leaf);
    FILE *f = fopen(full, "rb");
    if (!f) f = fopen(path, "rb");
    if (!f) return -1;
    int64_t *dst = mfs_slot_ptr(2);
    int n = 0, ch;
    while ((ch = fgetc(f)) != EOF && n < MFS_DATA_CAP - 1) dst[n++] = ch;
    dst[n] = 0;
    fclose(f);
    g_inodes[2].used = 1;
    g_inodes[2].type = 1; /* FT_FILE */
    g_inodes[2].slot = 2;
    g_inodes[2].size = n;
    return 2;
}

#include "cc.h"

static void write_be(FILE *f, uint64_t v, int is64) {
    uint8_t b[8];
    int n = is64 ? 8 : 4;
    for (int i = n - 1; i >= 0; i--) { b[i] = (uint8_t)(v & 0xFF); v >>= 8; }
    fwrite(b, 1, (size_t)n, f);
}

int main(int argc, char **argv) {
    int opt = 2;
    const char *in_path = NULL;
    const char *out_path = NULL;
    g_cc_base_addr = 0x1000;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-64") == 0) g_host_is64 = 1;
        else if (strcmp(argv[i], "-32") == 0) g_host_is64 = 0;
        else if (strcmp(argv[i], "-O0") == 0) opt = 0;
        else if (strcmp(argv[i], "-O2") == 0) opt = 2;
        else if (strcmp(argv[i], "-I") == 0 && i + 1 < argc) g_inc_dir = argv[++i];
        else if (strcmp(argv[i], "--base") == 0 && i + 1 < argc) g_cc_base_addr = (int)strtol(argv[++i], NULL, 0);
        else if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) out_path = argv[++i];
        else in_path = argv[i];
    }
    if (!in_path || !out_path) {
        fprintf(stderr, "Usage: %s [-64|-32] [-O0|-O2] [-I dir] -o out.mexe in.c\n", argv[0]);
        return 1;
    }

    FILE *f = fopen(in_path, "rb");
    if (!f) { perror(in_path); return 1; }
    char src[4096];
    size_t n = fread(src, 1, sizeof(src) - 1, f);
    src[n] = 0;
    fclose(f);

    g_inodes[1].used = 1;
    g_inodes[1].type = 4; /* FT_BIN */
    g_inodes[1].slot = 1;
    g_inodes[1].size = 0;

    int words = maynix_cc_compile(src, 1, opt);
    if (words < 0) {
        fprintf(stderr, "cc_host: compile error in %s (pos=%d len=%d)\n", in_path, g_cc_pos, g_cc_len);
        return 1;
    }

    FILE *out = fopen(out_path, "wb");
    if (!out) { perror(out_path); return 1; }
    for (int i = 0; i < words; i++) write_be(out, (uint64_t)g_host_img[i], g_host_is64);
    fclose(out);
    printf("cc_host -O%d: %s -> %s (%dw MEXE%d)\n", opt, in_path, out_path, words, g_host_is64 ? 64 : 32);
    return 0;
}
