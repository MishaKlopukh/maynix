/* ============================================================================
 * mkdisk — MAYNIX Bootable Block Disk & MFS3 Image Builder
 *   Packs:
 *     - Sector 0         : MXBT Boot Superblock
 *     - Sectors 1..255   : Stage-2 Bootloader + Linked MAYNIX Kernel
 *     - Sectors 256..     : Pre-formatted MFS3 filesystem populated from rootfs
 * ============================================================================ */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <dirent.h>
#include <sys/stat.h>

#define SECTOR_WORDS   256
#define MXBT_MAGIC     0x4D584254ULL
#define MFS3_MAGIC     0x4D465333ULL
#define STAGE2_ORG     0xFA00
#define MFS_LBA_START  256
#define MFS_DEF_BLKS   16384
#define MFS_MAX_BLKS   16384
#define MFS_MAX_INODES 512
#define MFS_BMP_SECS   2
#define MFS_INO_LBA    3
#define MFS_INO_SECS   32
#define MFS_DATA_START 35
#define MFS_DIRECT     5
#define MFS_META_MAX   512

#define MFS_META_VALID (1 << 28)
#define MFS_META_BYTES (1 << 29)  /* File uses byte-based access instead of word-based */
#define MFS_PACK_META(mode, uid, gid) (MFS_META_VALID | (((gid) & 255) << 20) | (((uid) & 255) << 12) | ((mode) & 0xFFF))

#define FT_FREE    0
#define FT_FILE    1
#define FT_DIR     2
#define FT_DEV     3
#define FT_BIN     4
#define FT_SYMLINK 5
#define FT_FIFO    6

typedef struct {
    int used;
    int type;
    int parent;
    int size;
    int bytes_file; /* 1 for byte-based, 0 for word-based */
    int direct[MFS_DIRECT];
    int indirect;
    int indirect2;
    char name[16];
} host_ino_t;

static host_ino_t g_ino[MFS_MAX_INODES];
static uint32_t   g_bmp[512];
static uint64_t  *g_mfs_disk;
static int        g_used_blks;
static int        g_mfs_blks = MFS_DEF_BLKS;

typedef struct {
    char path[1024];
    int bytes_mode;
    int seen;
} host_file_meta_t;

static host_file_meta_t g_file_meta[MFS_META_MAX];
static int g_file_meta_count;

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

/* ---- Host-side MFS3 Builder ---- */
static void h_mfs_init(uint64_t *disk) {
    g_mfs_disk = &disk[MFS_LBA_START * SECTOR_WORDS];
    memset(g_ino, 0, sizeof(g_ino));
    memset(g_bmp, 0, sizeof(g_bmp));
    for (int i = 0; i < MFS_MAX_INODES; i++) {
        for (int k = 0; k < MFS_DIRECT; k++) g_ino[i].direct[k] = -1;
        g_ino[i].indirect = -1;
        g_ino[i].indirect2 = -1;
    }
    for (int b = 0; b < MFS_DATA_START; b++) {
        g_bmp[b >> 5] |= (1u << (b & 31));
    }
    g_used_blks = MFS_DATA_START;
    g_ino[0].used = 1;
    g_ino[0].type = FT_DIR;
    g_ino[0].parent = 0;
    strcpy(g_ino[0].name, "/");
}

static int h_blk_alloc(void) {
    for (int b = MFS_DATA_START; b < g_mfs_blks; b++) {
        if (!((g_bmp[b >> 5] >> (b & 31)) & 1u)) {
            g_bmp[b >> 5] |= (1u << (b & 31));
            g_used_blks++;
            memset(&g_mfs_disk[b * SECTOR_WORDS], 0, SECTOR_WORDS * sizeof(uint64_t));
            return b;
        }
    }
    fprintf(stderr, "mkdisk: MFS3 out of data blocks (%d)\n", g_mfs_blks);
    exit(1);
}

static int h_ino_alloc(void) {
    for (int i = 1; i < MFS_MAX_INODES; i++) {
        if (!g_ino[i].used) return i;
    }
    fprintf(stderr, "mkdisk: MFS3 out of inodes (%d)\n", MFS_MAX_INODES);
    exit(1);
}

static int h_find_child(int dir, const char *name) {
    for (int i = 1; i < MFS_MAX_INODES; i++) {
        if (g_ino[i].used && g_ino[i].parent == dir && strcmp(g_ino[i].name, name) == 0) return i;
    }
    return -1;
}

static void h_check_name(const char *name, const char *path) {
    size_t len = strlen(name);
    if (len == 0 || len > 15) {
        fprintf(stderr, "mkdisk: MFS3 name component '%s' is %zu bytes (limit 1..15) in '%s'\n",
                name, len, path);
        exit(1);
    }
}

static int h_mkdir_p(const char *path) {
    int cur = 0;
    const char *p = path;
    while (*p == '/') p++;
    while (*p) {
        char comp[16];
        int k = 0;
        int too_long = 0;
        while (*p && *p != '/') {
            if (k < 15) comp[k++] = *p;
            else too_long = 1;
            p++;
        }
        comp[k] = 0;
        if (too_long) {
            fprintf(stderr, "mkdisk: MFS3 path component exceeds 15 bytes in '%s'\n", path);
            exit(1);
        }
        h_check_name(comp, path);
        while (*p == '/') p++;
        int next = h_find_child(cur, comp);
        if (next < 0) {
            next = h_ino_alloc();
            g_ino[next].used = 1;
            g_ino[next].type = FT_DIR;
            g_ino[next].parent = cur;
            strncpy(g_ino[next].name, comp, 15);
        }
        cur = next;
    }
    return cur;
}

static int h_create_path(const char *path, int ftype) {
    const char *sl = strrchr(path, '/');
    int pdir = 0;
    const char *leaf = path;
    if (sl) {
        char dpath[128];
        size_t dl = (size_t)(sl - path);
        if (dl >= sizeof(dpath)) dl = sizeof(dpath) - 1;
        memcpy(dpath, path, dl);
        dpath[dl] = 0;
        pdir = h_mkdir_p(dpath);
        leaf = sl + 1;
    }
    h_check_name(leaf, path);
    int ex = h_find_child(pdir, leaf);
    if (ex >= 0) return ex;
    int ino = h_ino_alloc();
    g_ino[ino].used = 1;
    g_ino[ino].type = ftype;
    g_ino[ino].parent = pdir;
    strncpy(g_ino[ino].name, leaf, 15);
    return ino;
}

static int h_get_blk(int ino, int bidx) {
    if (bidx < MFS_DIRECT) {
        if (g_ino[ino].direct[bidx] < 0) g_ino[ino].direct[bidx] = h_blk_alloc();
        return g_ino[ino].direct[bidx];
    }
    int rel = bidx - MFS_DIRECT;
    if (rel < SECTOR_WORDS) {
        if (g_ino[ino].indirect < 0) {
            g_ino[ino].indirect = h_blk_alloc();
            uint64_t *ib = &g_mfs_disk[g_ino[ino].indirect * SECTOR_WORDS];
            for (int i = 0; i < SECTOR_WORDS; i++) ib[i] = (uint64_t)-1LL;
        }
        uint64_t *ib = &g_mfs_disk[g_ino[ino].indirect * SECTOR_WORDS];
        if ((int64_t)ib[rel] < 0) ib[rel] = (uint64_t)h_blk_alloc();
        return (int)ib[rel];
    }
    int rel2 = rel - SECTOR_WORDS;
    int l1 = rel2 / SECTOR_WORDS;
    int l2 = rel2 % SECTOR_WORDS;
    if (l1 >= SECTOR_WORDS) {
        fprintf(stderr, "mkdisk: file '%s' exceeds MFS3 max size\n", g_ino[ino].name);
        exit(1);
    }
    if (g_ino[ino].indirect2 < 0) {
        g_ino[ino].indirect2 = h_blk_alloc();
        uint64_t *ib2 = &g_mfs_disk[g_ino[ino].indirect2 * SECTOR_WORDS];
        for (int i = 0; i < SECTOR_WORDS; i++) ib2[i] = (uint64_t)-1LL;
    }
    uint64_t *ib2 = &g_mfs_disk[g_ino[ino].indirect2 * SECTOR_WORDS];
    if ((int64_t)ib2[l1] < 0) {
        int sub = h_blk_alloc();
        uint64_t *ib1 = &g_mfs_disk[sub * SECTOR_WORDS];
        for (int i = 0; i < SECTOR_WORDS; i++) ib1[i] = (uint64_t)-1LL;
        ib2[l1] = (uint64_t)sub;
    }
    uint64_t *ib1 = &g_mfs_disk[(int)ib2[l1] * SECTOR_WORDS];
    if ((int64_t)ib1[l2] < 0) ib1[l2] = (uint64_t)h_blk_alloc();
    return (int)ib1[l2];
}

static int h_file_bytes_mode(const char *mfs_path) {
    for (int i = 0; i < g_file_meta_count; i++) {
        if (strcmp(g_file_meta[i].path, mfs_path) == 0) {
            g_file_meta[i].seen = 1;
            return g_file_meta[i].bytes_mode;
        }
    }
    return -1;
}

static void h_write_host_file(const char *mfs_path, const char *host_path,
                              int is64, int executable) {
    int bytes_mode = h_file_bytes_mode(mfs_path);
    if (executable) {
        if (bytes_mode == 1) {
            fprintf(stderr, "mkdisk: executable '%s' cannot use byte mode\n", mfs_path);
            exit(1);
        }
        size_t n = 0;
        uint64_t *words = read_bin_words(host_path, is64, &n);
        int ino = h_create_path(mfs_path, FT_BIN);
        for (size_t i = 0; i < n; i++) {
            int blk = h_get_blk(ino, (int)(i >> 8));
            g_mfs_disk[blk * SECTOR_WORDS + (i & 255)] = words[i];
        }
        g_ino[ino].size = (int)n;
        g_ino[ino].bytes_file = 0;
        free(words);
        return;
    }

    FILE *f = fopen(host_path, "rb");
    if (!f) { perror(host_path); exit(1); }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *buf = malloc((size_t)(sz > 0 ? sz : 1));
    if (!buf) { perror("malloc"); exit(1); }
    size_t n = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    int ino = h_create_path(mfs_path, FT_FILE);
    g_ino[ino].bytes_file = bytes_mode < 0 ? 1 : bytes_mode;
    for (size_t i = 0; i < n; i++) {
        int blk = h_get_blk(ino, (int)(i >> 8));
        g_mfs_disk[blk * SECTOR_WORDS + (i & 255)] = (uint64_t)buf[i];
    }
    g_ino[ino].size = (int)n;
    free(buf);
}

/* Optional rootfs/.mfsmeta lines: "bytes /path" or "words /path". */
static void h_load_file_metadata(const char *rootfs_path) {
    char path[1024];
    int pn = snprintf(path, sizeof(path), "%s/.mfsmeta", rootfs_path);
    if (pn < 0 || (size_t)pn >= sizeof(path)) {
        fprintf(stderr, "mkdisk: rootfs path too long for metadata file\n");
        exit(1);
    }
    FILE *f = fopen(path, "r");
    if (!f) {
        if (errno == ENOENT) return;
        perror(path);
        exit(1);
    }

    char line[1200];
    int line_no = 0;
    while (fgets(line, sizeof(line), f)) {
        line_no++;
        char *first = line;
        while (*first == ' ' || *first == '\t' || *first == '\r' || *first == '\n') first++;
        if (*first == '\0' || *first == '#') continue;
        char mode[16], mfs_path[1024], extra;
        int fields = sscanf(line, " %15s %1023s %c", mode, mfs_path, &extra);
        if (fields != 2 || (strcmp(mode, "bytes") && strcmp(mode, "words")) ||
            mfs_path[0] != '/') {
            fprintf(stderr, "mkdisk: invalid %s:%d (expected 'bytes /path' or 'words /path')\n",
                    path, line_no);
            fclose(f);
            exit(1);
        }
        if (g_file_meta_count >= MFS_META_MAX) {
            fprintf(stderr, "mkdisk: too many entries in '%s' (max %d)\n", path, MFS_META_MAX);
            fclose(f);
            exit(1);
        }
        for (int i = 0; i < g_file_meta_count; i++) {
            if (strcmp(g_file_meta[i].path, mfs_path) == 0) {
                fprintf(stderr, "mkdisk: duplicate metadata for '%s' in '%s'\n", mfs_path, path);
                fclose(f);
                exit(1);
            }
        }
        host_file_meta_t *meta = &g_file_meta[g_file_meta_count++];
        strcpy(meta->path, mfs_path);
        meta->bytes_mode = strcmp(mode, "bytes") == 0;
        meta->seen = 0;
    }
    if (ferror(f)) {
        perror(path);
        fclose(f);
        exit(1);
    }
    fclose(f);
}

static void h_populate_rootfs_dir(const char *host_dir, const char *mfs_dir, int is64) {
    DIR *dir = opendir(host_dir);
    if (!dir) {
        fprintf(stderr, "mkdisk: cannot open rootfs directory '%s'\n", host_dir);
        exit(1);
    }

    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) continue;
        if (!strcmp(mfs_dir, "/") && !strcmp(entry->d_name, ".mfsmeta")) continue;

        char host_path[1024];
        char mfs_path[1024];
        int hn = snprintf(host_path, sizeof(host_path), "%s/%s", host_dir, entry->d_name);
        int mn = snprintf(mfs_path, sizeof(mfs_path), "%s%s%s", mfs_dir,
                          !strcmp(mfs_dir, "/") ? "" : "/", entry->d_name);
        if (hn < 0 || (size_t)hn >= sizeof(host_path) ||
            mn < 0 || (size_t)mn >= sizeof(mfs_path)) {
            fprintf(stderr, "mkdisk: rootfs path too long under '%s'\n", host_dir);
            closedir(dir);
            exit(1);
        }
        h_check_name(entry->d_name, mfs_dir);

        struct stat st;
        if (lstat(host_path, &st) != 0) {
            perror(host_path);
            closedir(dir);
            exit(1);
        }
        if (S_ISDIR(st.st_mode)) {
            h_mkdir_p(mfs_path);
            h_populate_rootfs_dir(host_path, mfs_path, is64);
        } else if (S_ISREG(st.st_mode)) {
            int executable = (st.st_mode & (S_IXUSR | S_IXGRP | S_IXOTH)) != 0;
            h_write_host_file(mfs_path, host_path, is64, executable);
        } else {
            fprintf(stderr, "mkdisk: unsupported rootfs entry '%s'\n", host_path);
            closedir(dir);
            exit(1);
        }
    }
    if (closedir(dir) != 0) {
        perror(host_dir);
        exit(1);
    }
}

static void h_populate_rootfs(const char *rootfs_path, int is64) {
    h_populate_rootfs_dir(rootfs_path, "/", is64);
}

static uint32_t mfs_sb_checksum(const uint64_t *sb) {
    uint32_t h = 0x13572468u;
    for (int i = 0; i < 8; i++) {
        h = (h * 33u + (uint32_t)(sb[i] & 0xFFFFFFFFULL)) & 0x7FFFFFFFu;
    }
    return h;
}

static int h_default_mode(int ftype) {
    if (ftype == FT_DIR)     return 0755;
    if (ftype == FT_BIN)     return 0755;
    if (ftype == FT_SYMLINK) return 0777;
    if (ftype == FT_DEV)     return 0666;
    if (ftype == FT_FIFO)    return 0644;
    return 0644;
}

static int h_mfs_finalize(int is64) {
    uint64_t mask = is64 ? ~0ULL : 0xFFFFFFFFULL;
    /* Sector +0: Superblock */
    uint64_t *sb = &g_mfs_disk[0];
    sb[0] = MFS3_MAGIC;
    sb[1] = g_mfs_blks;
    sb[2] = 1;
    sb[3] = MFS_INO_LBA;
    sb[4] = MFS_DATA_START;
    sb[5] = MFS_MAX_INODES;
    sb[6] = MFS_BMP_SECS;
    sb[7] = 1; /* clean flag */
    sb[8] = mfs_sb_checksum(sb);
    sb[9] = 1; /* sync generation */

    /* Sectors +1..+2: 2-Sector Bitmap (512 words * 32 bits = 16,384 blocks) */
    for (int bsec = 0; bsec < MFS_BMP_SECS; bsec++) {
        uint64_t *bm = &g_mfs_disk[(1 + bsec) * SECTOR_WORDS];
        for (int i = 0; i < SECTOR_WORDS; i++) bm[i] = g_bmp[bsec * SECTOR_WORDS + i];
    }

    /* Sectors +3..+34: 512-Inode Table */
    int n_used = 0;
    for (int sec = 0; sec < MFS_INO_SECS; sec++) {
        uint64_t *ib = &g_mfs_disk[(MFS_INO_LBA + sec) * SECTOR_WORDS];
        for (int i = 0; i < 16; i++) {
            int ino = sec * 16 + i;
            int off = i * 16;
            int u = g_ino[ino].used;
            if (u) n_used++;
            ib[off + 0] = u ? 1 : 0;
            ib[off + 1] = u ? (uint64_t)g_ino[ino].type : 0;
            ib[off + 2] = u ? (uint64_t)g_ino[ino].parent : 0;
            ib[off + 3] = u ? (uint64_t)g_ino[ino].size : 0;
            for (int k = 0; k < MFS_DIRECT; k++) {
                ib[off + 4 + k] = (u ? (uint64_t)(int64_t)g_ino[ino].direct[k] : (uint64_t)-1LL) & mask;
            }
            ib[off + 9]  = (u ? (uint64_t)(int64_t)g_ino[ino].indirect  : (uint64_t)-1LL) & mask;
            ib[off + 10] = (u ? (uint64_t)(int64_t)g_ino[ino].indirect2 : (uint64_t)-1LL) & mask;
            ib[off + 11] = u ? (uint64_t)MFS_PACK_META(h_default_mode(g_ino[ino].type), 0, 0) | (g_ino[ino].bytes_file ? MFS_META_BYTES : 0) : 0;
            for (int k = 0; k < 4; k++) {
                uint64_t w = 0;
                if (u) {
                    w = ((uint64_t)(uint8_t)g_ino[ino].name[k*4+0] << 24) |
                        ((uint64_t)(uint8_t)g_ino[ino].name[k*4+1] << 16) |
                        ((uint64_t)(uint8_t)g_ino[ino].name[k*4+2] << 8)  |
                        ((uint64_t)(uint8_t)g_ino[ino].name[k*4+3]);
                }
                ib[off + 12 + k] = w;
            }
        }
    }
    return n_used;
}

int main(int argc, char **argv) {
    int is64 = 1;
    const char *s2_path = NULL;
    const char *k_path  = NULL;
    const char *out_path = NULL;
    const char *rootfs_path = NULL;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-64") == 0) is64 = 1;
        else if (strcmp(argv[i], "-32") == 0) is64 = 0;
        else if (strcmp(argv[i], "-s2") == 0 && i + 1 < argc) s2_path = argv[++i];
        else if (strcmp(argv[i], "-k") == 0 && i + 1 < argc)  k_path  = argv[++i];
        else if (strcmp(argv[i], "-blks") == 0 && i + 1 < argc) {
            g_mfs_blks = atoi(argv[++i]);
            if (g_mfs_blks < 256) g_mfs_blks = 256;
            if (g_mfs_blks > MFS_MAX_BLKS) g_mfs_blks = MFS_MAX_BLKS;
        }
        else if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) out_path = argv[++i];
        else if (strcmp(argv[i], "-rootfs") == 0 && i + 1 < argc) rootfs_path = argv[++i];
        else {
            fprintf(stderr, "mkdisk: unknown or incomplete option '%s'\n", argv[i]);
            return 1;
        }
    }
    if (!s2_path || !k_path || !out_path) {
        fprintf(stderr, "Usage: %s <-64|-32> -s2 stage2.bin -k kernel.bin -rootfs path [-blks count] -o disk.img\n", argv[0]);
        return 1;
    }
    
    if (!rootfs_path) {
        fprintf(stderr, "mkdisk: -rootfs path is required\n");
        return 1;
    }

    size_t s2_total = 0, k_total = 0;
    uint64_t *s2_all = read_bin_words(s2_path, is64, &s2_total);
    uint64_t *k_all  = read_bin_words(k_path,  is64, &k_total);

    if (s2_total <= STAGE2_ORG) {
        fprintf(stderr, "mkdisk: stage2 binary too short (%zu words <= 0x%X)\n", s2_total, STAGE2_ORG);
        return 1;
    }
    /* Stage 2 occupies LRAM from STAGE2_ORG upward while loading, and
     * deliberately skips those words. Reject images it would truncate. */
    if (k_total > STAGE2_ORG) {
        fprintf(stderr, "mkdisk: kernel (%zu words) exceeds stage-2 load limit (%d)\n",
                k_total, STAGE2_ORG);
        free(s2_all);
        free(k_all);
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

    size_t total_sectors = (size_t)(MFS_LBA_START + g_mfs_blks);
    uint64_t *disk = calloc(total_sectors * SECTOR_WORDS, sizeof(uint64_t));
    if (!disk) { perror("calloc"); return 1; }

    /* Sector 0: MXBT Boot Superblock */
    disk[0] = MXBT_MAGIC;
    disk[1] = is64 ? 64 : 32;
    disk[2] = s2_lba;
    disk[3] = s2_secs;
    disk[4] = STAGE2_ORG;
    disk[5] = s2_all[0];
    disk[6] = k_lba;
    disk[7] = k_secs;
    disk[8] = k_all[0];
    disk[9] = MFS_LBA_START;

    memcpy(&disk[s2_lba * SECTOR_WORDS], &s2_all[STAGE2_ORG], s2_words * sizeof(uint64_t));
    memcpy(&disk[k_lba * SECTOR_WORDS], k_all, k_total * sizeof(uint64_t));

    /* Pre-format MFS3 root filesystem starting at LBA 256. */
    h_mfs_init(disk);
    h_load_file_metadata(rootfs_path);
    
    /* Ensure the base system directories and device nodes exist. */
    h_mkdir_p("/bin");
    h_mkdir_p("/sbin");
    h_mkdir_p("/etc");
    h_mkdir_p("/src");
    h_mkdir_p("/tmp");
    h_mkdir_p("/dev");
    
    h_create_path("/dev/null", FT_DEV);
    h_create_path("/dev/console", FT_DEV);
    h_create_path("/dev/tty", FT_DEV);
    h_create_path("/dev/stdin", FT_DEV);
    h_create_path("/dev/stdout", FT_DEV);
    h_create_path("/dev/stderr", FT_DEV);

    /* Populate from rootfs directory */
    h_populate_rootfs(rootfs_path, is64);
    /* The self-hosted compiler searches /include/{libc,maynix}. Keep a
     * single copy of the installed headers under /usr/include. */
    int usr = h_find_child(0, "usr");
    if (usr >= 0 && h_find_child(usr, "include") >= 0 && h_find_child(0, "include") < 0) {
        const char target[] = "/usr/include";
        int link = h_create_path("/include", FT_SYMLINK);
        int blk = h_get_blk(link, 0);
        g_ino[link].size = sizeof(target) - 1;
        for (int i = 0; i < g_ino[link].size; i++)
            g_mfs_disk[blk * SECTOR_WORDS + i] = target[i];
    }
    for (int i = 0; i < g_file_meta_count; i++) {
        if (!g_file_meta[i].seen) {
            fprintf(stderr, "mkdisk: metadata path '%s' was not imported from rootfs\n",
                    g_file_meta[i].path);
            return 1;
        }
    }

    int mfs_inos = h_mfs_finalize(is64);

    FILE *out = fopen(out_path, "wb");
    if (!out) { perror(out_path); return 1; }
    for (size_t i = 0; i < total_sectors * SECTOR_WORDS; i++) {
        write_be_word(out, disk[i], is64);
    }
    fclose(out);
    printf("mkdisk: wrote %s (%db, stage2=%zuw/%zus, kernel=%zuw/%zus, mfs3=%d/%d inos %d/%d blks)\n",
            out_path, is64 ? 64 : 32, s2_words, s2_secs, k_total, k_secs,
            mfs_inos, MFS_MAX_INODES, g_used_blks, g_mfs_blks);

    free(disk);
    free(s2_all);
    free(k_all);
    return 0;
}
