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
#define MFS3_MAGIC     0x4D465333ULL
#define MXAP_MAGIC     0x4D584150ULL
#define STAGE2_ORG     0xF000
#define MFS_LBA_START  256
#define MFS_NUM_BLKS   1280
#define TC_LBA_START   1536
#define APP_DIR_LBA    1900
#define TOTAL_SECTORS  2048
#define MAX_PACK_APPS  24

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
    const char *cc_path = NULL;
    const char *as_path = NULL;
    const char *ld_path = NULL;
    const char *out_path = NULL;
    const char *app_names[MAX_PACK_APPS];
    const char *app_paths[MAX_PACK_APPS];
    int n_apps = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-64") == 0) is64 = 1;
        else if (strcmp(argv[i], "-32") == 0) is64 = 0;
        else if (strcmp(argv[i], "-s2") == 0 && i + 1 < argc) s2_path = argv[++i];
        else if (strcmp(argv[i], "-k") == 0 && i + 1 < argc)  k_path  = argv[++i];
        else if (strcmp(argv[i], "-cc") == 0 && i + 1 < argc) cc_path = argv[++i];
        else if (strcmp(argv[i], "-as") == 0 && i + 1 < argc) as_path = argv[++i];
        else if (strcmp(argv[i], "-ld") == 0 && i + 1 < argc) ld_path = argv[++i];
        else if (strcmp(argv[i], "-b") == 0 && i + 1 < argc && n_apps < MAX_PACK_APPS) {
            char *spec = argv[++i];
            char *eq = strchr(spec, '=');
            if (eq) {
                *eq = '\0';
                app_names[n_apps] = spec;
                app_paths[n_apps] = eq + 1;
                n_apps++;
            }
        }
        else if (strcmp(argv[i], "-o") == 0 && i + 1 < argc)  out_path = argv[++i];
    }
    if (!s2_path || !k_path || !out_path) {
        fprintf(stderr, "Usage: %s <-64|-32> -s2 stage2.bin -k kernel.bin [-cc cc_native.bin] [-as as_native.bin] -o disk.img\n", argv[0]);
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

    /* Optionally pack native self-hosting toolchain binaries starting at TC_LBA_START */
    size_t next_lba = TC_LBA_START;
    size_t cc_lba = 0, cc_secs = 0, as_lba = 0, as_secs = 0, ld_lba = 0, ld_secs = 0;
    if (cc_path) {
        size_t cc_n = 0;
        uint64_t *cc_all = read_bin_words(cc_path, is64, &cc_n);
        cc_lba = next_lba;
        cc_secs = (cc_n + SECTOR_WORDS - 1) / SECTOR_WORDS;
        if (cc_lba + cc_secs > TOTAL_SECTORS) {
            fprintf(stderr, "mkdisk: cc_native (%zu secs) overflows disk\n", cc_secs);
            return 1;
        }
        memcpy(&disk[cc_lba * SECTOR_WORDS], cc_all, cc_n * sizeof(uint64_t));
        next_lba += cc_secs;
        free(cc_all);
    }
    if (as_path) {
        size_t as_n = 0;
        uint64_t *as_all = read_bin_words(as_path, is64, &as_n);
        as_lba = next_lba;
        as_secs = (as_n + SECTOR_WORDS - 1) / SECTOR_WORDS;
        if (as_lba + as_secs > TOTAL_SECTORS) {
            fprintf(stderr, "mkdisk: as_native (%zu secs) overflows disk\n", as_secs);
            return 1;
        }
        memcpy(&disk[as_lba * SECTOR_WORDS], as_all, as_n * sizeof(uint64_t));
        next_lba += as_secs;
        free(as_all);
    }
    if (ld_path) {
        size_t ld_n = 0;
        uint64_t *ld_all = read_bin_words(ld_path, is64, &ld_n);
        ld_lba = next_lba;
        ld_secs = (ld_n + SECTOR_WORDS - 1) / SECTOR_WORDS;
        if (ld_lba + ld_secs > TOTAL_SECTORS) {
            fprintf(stderr, "mkdisk: ld_native (%zu secs) overflows disk\n", ld_secs);
            return 1;
        }
        memcpy(&disk[ld_lba * SECTOR_WORDS], ld_all, ld_n * sizeof(uint64_t));
        next_lba += ld_secs;
        free(ld_all);
    }
    disk[10] = cc_lba;
    disk[11] = cc_secs;
    disk[12] = as_lba;
    disk[13] = as_secs;
    disk[14] = ld_lba;
    disk[15] = ld_secs;

    /* Pack standalone /bin MEXE/MEX2 app bundle at APP_DIR_LBA (1900) */
    if (n_apps > 0) {
        if (next_lba > APP_DIR_LBA) {
            fprintf(stderr, "mkdisk: toolchain (%zu) overlaps APP_DIR_LBA (%d)\n", next_lba, APP_DIR_LBA);
            return 1;
        }
        uint64_t *dir = &disk[APP_DIR_LBA * SECTOR_WORDS];
        dir[0] = MXAP_MAGIC;
        dir[1] = (uint64_t)n_apps;
        size_t app_lba = APP_DIR_LBA + 1;
        for (int a = 0; a < n_apps; a++) {
            size_t an = 0;
            uint64_t *abuf = read_bin_words(app_paths[a], is64, &an);
            size_t asecs = (an + SECTOR_WORDS - 1) / SECTOR_WORDS;
            if (app_lba + asecs > TOTAL_SECTORS) {
                fprintf(stderr, "mkdisk: app %s (%zu secs) overflows disk\n", app_names[a], asecs);
                return 1;
            }
            memcpy(&disk[app_lba * SECTOR_WORDS], abuf, an * sizeof(uint64_t));
            size_t off = 8 + (size_t)a * 8;
            dir[off + 0] = app_lba;
            dir[off + 1] = an;
            char nm[16];
            memset(nm, 0, sizeof(nm));
            strncpy(nm, app_names[a], 15);
            for (int k = 0; k < 4; k++) {
                dir[off + 2 + k] = ((uint64_t)(uint8_t)nm[k*4+0] << 24) |
                                   ((uint64_t)(uint8_t)nm[k*4+1] << 16) |
                                   ((uint64_t)(uint8_t)nm[k*4+2] << 8)  |
                                   ((uint64_t)(uint8_t)nm[k*4+3]);
            }
            app_lba += asecs;
            free(abuf);
        }
    }

    FILE *out = fopen(out_path, "wb");
    if (!out) { perror(out_path); return 1; }
    for (size_t i = 0; i < TOTAL_SECTORS * SECTOR_WORDS; i++) {
        write_be_word(out, disk[i], is64);
    }
    fclose(out);
    printf("mkdisk: wrote %s (%db, stage2=%zuw/%zus @LBA %zu, kernel=%zuw/%zus @LBA %zu, mfs=@LBA %d, cc=%zus@%zu, as=%zus@%zu, ld=%zus@%zu)\n",
           out_path, is64 ? 64 : 32, s2_words, s2_secs, s2_lba, k_total, k_secs, k_lba, MFS_LBA_START,
           cc_secs, cc_lba, as_secs, as_lba, ld_secs, ld_lba);

    free(disk);
    free(s2_all);
    free(k_all);
    return 0;
}
