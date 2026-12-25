/* ============================================================================
 * mkdisk — MAYNIX Bootable Block Disk Image Builder
 *   Packs Sector 0 (MXBT Boot Superblock), Stage-2 Bootloader (linked at
 *   0xC000), and MAYNIX Kernel binary into a bootable Block Disk image.
 *
 *   Usage: mkdisk <-64|-32> -s2 stage2.bin -k kernel.bin -o disk.img
 * ============================================================================ */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SECTOR_WORDS   256
#define MXBT_MAGIC     0x4D584254ULL
#define STAGE2_ORG     0xC000
#define MFS_LBA_START  200
#define TOTAL_SECTORS  512

static uint64_t read_be_word(FILE *f, int is64) {
    uint8_t b[8] = {0};
    int n = is64 ? 8 : 4;
    if (fread(b, 1, (size_t)n, f) != (size_t)n) return 0;
    uint64_t v = 0;
    for (int i = 0; i < n; i++) v = (v << 8) | (uint64_t)b[i];
    return v;
}

static void write_be_word(FILE *f, uint64_t v, int is64) {
    uint8_t b[8];
    int n = is64 ? 8 : 4;
    for (int i = n - 1; i >= 0; i--) {
        b[i] = (uint8_t)(v & 0xFF);
        v >>= 8;
    }
    fwrite(b, 1, (size_t)n, f);
}

static uint64_t *read_bin_words(const char *path, int is64, size_t *out_n) {
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); exit(1); }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    size_t ws = is64 ? 8 : 4;
    size_t n = (size_t)sz / ws;
    uint64_t *buf = calloc(n > 0 ? n : 1, sizeof(uint64_t));
    if (!buf) { perror("calloc"); exit(1); }
    for (size_t i = 0; i < n; i++) buf[i] = read_be_word(f, is64);
    fclose(f);
    *out_n = n;
    return buf;
}

int main(int argc, char **argv) {
    int is64 = 1;
    const char *s2_path = NULL;
    const char *k_path  = NULL;
    const char *out_path = NULL;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-64") == 0) is64 = 1;
        else if (strcmp(argv[i], "-32") == 0) is64 = 0;
        else if (strcmp(argv[i], "-s2") == 0 && i + 1 < argc) s2_path = argv[++i];
        else if (strcmp(argv[i], "-k") == 0 && i + 1 < argc)  k_path  = argv[++i];
        else if (strcmp(argv[i], "-o") == 0 && i + 1 < argc)  out_path = argv[++i];
    }
    if (!s2_path || !k_path || !out_path) {
        fprintf(stderr, "Usage: %s <-64|-32> -s2 stage2.bin -k kernel.bin -o disk.img\n", argv[0]);
        return 1;
    }

    size_t s2_total = 0, k_total = 0;
    uint64_t *s2_all = read_bin_words(s2_path, is64, &s2_total);
    uint64_t *k_all  = read_bin_words(k_path,  is64, &k_total);

    if (s2_total <= STAGE2_ORG) {
        fprintf(stderr, "mkdisk: stage2 binary too short (%zu words <= 0x%X)\n", s2_total, STAGE2_ORG);
        return 1;
    }
    size_t s2_words = s2_total - STAGE2_ORG;
    size_t s2_secs  = (s2_words + SECTOR_WORDS - 1) / SECTOR_WORDS;
    size_t k_secs   = (k_total  + SECTOR_WORDS - 1) / SECTOR_WORDS;
    size_t s2_lba   = 1;
    size_t k_lba    = s2_lba + s2_secs;

    if (k_lba + k_secs >= MFS_LBA_START) {
        fprintf(stderr, "mkdisk: kernel (%zu secs) overflows MFS_LBA_START (%d)\n", k_secs, MFS_LBA_START);
        return 1;
    }

    uint64_t *disk = calloc(TOTAL_SECTORS * SECTOR_WORDS, sizeof(uint64_t));
    if (!disk) { perror("calloc"); return 1; }

    /* Sector 0: MXBT Boot Superblock */
    disk[0] = MXBT_MAGIC;
    disk[1] = is64 ? 64 : 32;
    disk[2] = s2_lba;
    disk[3] = s2_secs;
    disk[4] = STAGE2_ORG;
    disk[5] = s2_all[0]; /* stage2 entry */
    disk[6] = k_lba;
    disk[7] = k_secs;
    disk[8] = k_all[0];  /* kernel entry */
    disk[9] = MFS_LBA_START;

    /* Copy Stage-2 image (starting at STAGE2_ORG) */
    memcpy(&disk[s2_lba * SECTOR_WORDS], &s2_all[STAGE2_ORG], s2_words * sizeof(uint64_t));

    /* Copy Kernel image (from word 0) */
    memcpy(&disk[k_lba * SECTOR_WORDS], k_all, k_total * sizeof(uint64_t));

    FILE *out = fopen(out_path, "wb");
    if (!out) { perror(out_path); return 1; }
    for (size_t i = 0; i < TOTAL_SECTORS * SECTOR_WORDS; i++) {
        write_be_word(out, disk[i], is64);
    }
    fclose(out);
    printf("mkdisk: wrote %s (%db, stage2=%zuw/%zus @LBA %zu, kernel=%zuw/%zus @LBA %zu, mfs=@LBA %d)\n",
           out_path, is64 ? 64 : 32, s2_words, s2_secs, s2_lba, k_total, k_secs, k_lba, MFS_LBA_START);

    free(disk);
    free(s2_all);
    free(k_all);
    return 0;
}
