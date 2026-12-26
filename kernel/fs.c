/* ============================================================================
 * MFS3 — Block-Allocated Disk Filesystem & SHRAM LRU Block Cache (kernel/fs.c)
 * ============================================================================ */

#include "fs.h"

mfs_inode_t g_inodes[MFS_MAX_INODES];
int g_cwd;
int g_mfs_total_blks;
int g_mfs_used_blks;
int g_mfs_disk_mode; /* 1=backed by Block Disk Tile 0x400, 0=96-block SHRAM ramdisk */

/* Block allocation bitmap (1280 blocks -> 80 words of 16 bits each) */
#define MFS_BMP_WORDS 80
static int g_bmp[MFS_BMP_WORDS];

/* 96-slot Write-Back LRU Block Cache in SHRAM Banks 2..7 (MFS_WIN_BASE) */
static int g_cache_blk[MFS_CACHE_SLOTS];
static int g_cache_dirty[MFS_CACHE_SLOTS];
static int g_cache_age[MFS_CACHE_SLOTS];
static int g_cache_tick;

static int *cache_slot_ptr(int slot) {
    vmm_map_win(MFS_WIN, TILE_SHRAM, 2 * VMM_BANK_WORDS);
    return (int *)(MFS_WIN_BASE + slot * MFS_BLK_WORDS);
}

static void disk_read_sector(int lba, int *dst) {
    vmm_map_win(BLK_WIN, TILE_BLK, 0);
    poke(BLK_LBA, lba);
    poke(BLK_CMD, 1);
    int i;
    for (i = 0; i < MFS_BLK_WORDS; i++) dst[i] = peek(BLK_BUF + i);
}

static void disk_write_sector(int lba, const int *src) {
    vmm_map_win(BLK_WIN, TILE_BLK, 0);
    int i;
    for (i = 0; i < MFS_BLK_WORDS; i++) poke(BLK_BUF + i, src[i]);
    poke(BLK_LBA, lba);
    poke(BLK_CMD, 2);
}

static void cache_init(void) {
    int i;
    for (i = 0; i < MFS_CACHE_SLOTS; i++) {
        g_cache_blk[i] = -1;
        g_cache_dirty[i] = 0;
        g_cache_age[i] = 0;
    }
    g_cache_tick = 1;
}

static int *cache_get(int rel_blk, int mark_dirty, int zero_new) {
    if (rel_blk < 0 || rel_blk >= g_mfs_total_blks) return (int *)0;
    if (!g_mfs_disk_mode) {
        /* RAM-disk mode: direct 1:1 mapping into 96 SHRAM slots */
        if (rel_blk >= MFS_CACHE_SLOTS) return (int *)0;
        int *p = cache_slot_ptr(rel_blk);
        if (zero_new) { int i; for (i = 0; i < MFS_BLK_WORDS; i++) p[i] = 0; }
        return p;
    }

    int i, hit = -1, empty = -1, victim = 0, oldest = 0x3FFFFFFF;
    for (i = 0; i < MFS_CACHE_SLOTS; i++) {
        if (g_cache_blk[i] == rel_blk) { hit = i; break; }
        if (g_cache_blk[i] < 0 && empty < 0) empty = i;
        if (g_cache_age[i] < oldest) { oldest = g_cache_age[i]; victim = i; }
    }
    if (hit >= 0) {
        g_cache_age[hit] = ++g_cache_tick;
        if (mark_dirty) g_cache_dirty[hit] = 1;
        int *p = cache_slot_ptr(hit);
        if (zero_new) { for (i = 0; i < MFS_BLK_WORDS; i++) p[i] = 0; }
        return p;
    }
    int slot = (empty >= 0) ? empty : victim;
    if (g_cache_blk[slot] >= 0 && g_cache_dirty[slot]) {
        int *oldp = cache_slot_ptr(slot);
        disk_write_sector(g_boot_mfs_lba + g_cache_blk[slot], oldp);
        g_cache_dirty[slot] = 0;
    }
    int *p = cache_slot_ptr(slot);
    if (zero_new) {
        for (i = 0; i < MFS_BLK_WORDS; i++) p[i] = 0;
        g_cache_dirty[slot] = 1;
    } else {
        disk_read_sector(g_boot_mfs_lba + rel_blk, p);
        g_cache_dirty[slot] = mark_dirty ? 1 : 0;
    }
    g_cache_blk[slot] = rel_blk;
    g_cache_age[slot] = ++g_cache_tick;
    return p;
}

static int bmp_is_set(int blk) {
    return (g_bmp[blk >> 4] >> (blk & 15)) & 1;
}

static void bmp_set(int blk, int v) {
    int w = blk >> 4, b = 1 << (blk & 15);
    if (v) { if (!(g_bmp[w] & b)) { g_bmp[w] |= b; g_mfs_used_blks++; } }
    else   { if (g_bmp[w] & b)    { g_bmp[w] &= ~b; g_mfs_used_blks--; } }
}

static int blk_alloc(void) {
    int start = g_mfs_disk_mode ? 10 : 0;
    int lim   = g_mfs_disk_mode ? g_mfs_total_blks : MFS_CACHE_SLOTS;
    int b;
    for (b = start; b < lim; b++) {
        if (!bmp_is_set(b)) {
            bmp_set(b, 1);
            cache_get(b, 1, 1);
            return b;
        }
    }
    return -1;
}

static void blk_free(int b) {
    int start = g_mfs_disk_mode ? 10 : 0;
    if (b >= start && b < g_mfs_total_blks) bmp_set(b, 0);
}

/* Map logical block index `bidx` (0..261) of inode `ino` to relative block number */
static int mfs_inode_get_blk(int ino, int bidx, int create) {
    if (bidx < 0 || bidx >= MFS_MAX_FILE_BLK) return -1;
    if (bidx < MFS_DIRECT_BLKS) {
        int b = g_inodes[ino].direct[bidx];
        if (b < 0 && create) {
            b = blk_alloc();
            if (b < 0) return -1;
            g_inodes[ino].direct[bidx] = b;
        }
        return b;
    }
    int ind = g_inodes[ino].indirect;
    if (ind < 0) {
        if (!create) return -1;
        ind = blk_alloc();
        if (ind < 0) return -1;
        int *ip = cache_get(ind, 1, 1);
        int i;
        for (i = 0; i < MFS_BLK_WORDS; i++) ip[i] = -1;
        g_inodes[ino].indirect = ind;
    }
    int idx = bidx - MFS_DIRECT_BLKS;
    int *ip = cache_get(ind, 0, 0);
    if (!ip) return -1;
    int b = ip[idx];
    if (b < 0 && create) {
        b = blk_alloc();
        if (b < 0) return -1;
        ip = cache_get(ind, 1, 0);
        ip[idx] = b;
    }
    return b;
}

int mfs_truncate(int ino) {
    if (ino <= 0 || ino >= MFS_MAX_INODES || !g_inodes[ino].used) return -1;
    int i;
    for (i = 0; i < MFS_DIRECT_BLKS; i++) {
        if (g_inodes[ino].direct[i] >= 0) {
            blk_free(g_inodes[ino].direct[i]);
            g_inodes[ino].direct[i] = -1;
        }
    }
    if (g_inodes[ino].indirect >= 0) {
        int *ip = cache_get(g_inodes[ino].indirect, 0, 0);
        if (ip) {
            for (i = 0; i < MFS_BLK_WORDS; i++) {
                if (ip[i] >= 0) blk_free(ip[i]);
            }
        }
        blk_free(g_inodes[ino].indirect);
        g_inodes[ino].indirect = -1;
    }
    g_inodes[ino].size = 0;
    return 0;
}

int mfs_read_at(int ino, int off, int *out, int len) {
    if (ino <= 0 || ino >= MFS_MAX_INODES || !g_inodes[ino].used) return -1;
    int sz = g_inodes[ino].size;
    if (off >= sz || len <= 0) return 0;
    if (off + len > sz) len = sz - off;
    int done = 0;
    while (done < len) {
        int cur = off + done;
        int bidx = cur >> 8;
        int boff = cur & 255;
        int chunk = MFS_BLK_WORDS - boff;
        if (chunk > len - done) chunk = len - done;
        int phys = mfs_inode_get_blk(ino, bidx, 0);
        if (phys < 0) break;
        int *p = cache_get(phys, 0, 0);
        if (!p) break;
        int k;
        for (k = 0; k < chunk; k++) out[done + k] = p[boff + k];
        done += chunk;
    }
    return done;
}

int mfs_write_at(int ino, int off, const int *in, int len) {
    if (ino <= 0 || ino >= MFS_MAX_INODES || !g_inodes[ino].used) return -1;
    if (len <= 0) return 0;
    int done = 0;
    while (done < len) {
        int cur = off + done;
        int bidx = cur >> 8;
        int boff = cur & 255;
        int chunk = MFS_BLK_WORDS - boff;
        if (chunk > len - done) chunk = len - done;
        int phys = mfs_inode_get_blk(ino, bidx, 1);
        if (phys < 0) break;
        int *p = cache_get(phys, 1, 0);
        if (!p) break;
        int k;
        for (k = 0; k < chunk; k++) p[boff + k] = in[done + k];
        done += chunk;
    }
    if (off + done > g_inodes[ino].size) g_inodes[ino].size = off + done;
    return done;
}

int mfs_read_bytes(int ino, int off, char *out, int len) {
    if (ino <= 0 || ino >= MFS_MAX_INODES || !g_inodes[ino].used) return -1;
    int sz = g_inodes[ino].size;
    if (off >= sz || len <= 0) return 0;
    if (off + len > sz) len = sz - off;
    int done = 0;
    while (done < len) {
        int cur = off + done;
        int bidx = cur >> 8;
        int boff = cur & 255;
        int chunk = MFS_BLK_WORDS - boff;
        if (chunk > len - done) chunk = len - done;
        int phys = mfs_inode_get_blk(ino, bidx, 0);
        if (phys < 0) break;
        int *p = cache_get(phys, 0, 0);
        if (!p) break;
        int k;
        for (k = 0; k < chunk; k++) out[done + k] = p[boff + k];
        done += chunk;
    }
    return done;
}

int mfs_write_bytes(int ino, int off, const char *in, int len) {
    if (ino <= 0 || ino >= MFS_MAX_INODES || !g_inodes[ino].used) return -1;
    if (len <= 0) return 0;
    int done = 0;
    while (done < len) {
        int cur = off + done;
        int bidx = cur >> 8;
        int boff = cur & 255;
        int chunk = MFS_BLK_WORDS - boff;
        if (chunk > len - done) chunk = len - done;
        int phys = mfs_inode_get_blk(ino, bidx, 1);
        if (phys < 0) break;
        int *p = cache_get(phys, 1, 0);
        if (!p) break;
        int k;
        for (k = 0; k < chunk; k++) p[boff + k] = in[done + k];
        done += chunk;
    }
    if (off + done > g_inodes[ino].size) g_inodes[ino].size = off + done;
    return done;
}

/* -------------------------------------------------------------------------- */
/* Path Resolution & Inode Operations                                         */
/* -------------------------------------------------------------------------- */
static void inode_clear(int ino) {
    g_inodes[ino].used = 0;
    g_inodes[ino].type = FT_FREE;
    g_inodes[ino].parent = 0;
    g_inodes[ino].size = 0;
    int i;
    for (i = 0; i < MFS_DIRECT_BLKS; i++) g_inodes[ino].direct[i] = -1;
    g_inodes[ino].indirect = -1;
    g_inodes[ino].entry_fn = 0;
    g_inodes[ino].name[0] = 0;
}

static int mfs_alloc_inode(void) {
    int i;
    for (i = 1; i < MFS_MAX_INODES; i++) {
        if (!g_inodes[i].used) { inode_clear(i); return i; }
    }
    return -1;
}

static int mfs_find_child(int dir_ino, const char *name) {
    int i;
    for (i = 1; i < MFS_MAX_INODES; i++) {
        if (g_inodes[i].used && g_inodes[i].parent == dir_ino &&
            k_strcmp(g_inodes[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

int mfs_resolve(int start_dir, const char *path) {
    if (!path || path[0] == 0) return start_dir;
    int cur = (path[0] == '/') ? 0 : start_dir;
    int pos = (path[0] == '/') ? 1 : 0;
    char comp[MFS_NAME_MAX];
    while (path[pos]) {
        while (path[pos] == '/') pos++;
        if (path[pos] == 0) break;
        int clen = 0;
        while (path[pos] && path[pos] != '/') {
            if (clen < MFS_NAME_MAX - 1) comp[clen++] = path[pos];
            pos++;
        }
        comp[clen] = 0;
        if (k_strcmp(comp, ".") == 0) continue;
        if (k_strcmp(comp, "..") == 0) { cur = g_inodes[cur].parent; continue; }
        if (g_inodes[cur].type != FT_DIR) return -1;
        int next = mfs_find_child(cur, comp);
        if (next < 0) return -1;
        cur = next;
    }
    return cur;
}

static int mfs_resolve_parent(int start_dir, const char *path, char *leaf_out) {
    int len = k_strlen(path);
    while (len > 1 && path[len - 1] == '/') len--;
    int slash = -1, i;
    for (i = len - 1; i >= 0; i--) {
        if (path[i] == '/') { slash = i; break; }
    }
    if (slash < 0) {
        k_strncpy(leaf_out, path, MFS_NAME_MAX);
        return start_dir;
    }
    char dirbuf[64];
    int dlen = (slash == 0) ? 1 : slash;
    if (dlen > 63) dlen = 63;
    for (i = 0; i < dlen; i++) dirbuf[i] = path[i];
    dirbuf[dlen] = 0;
    int j = 0;
    for (i = slash + 1; i < len && j < MFS_NAME_MAX - 1; i++) leaf_out[j++] = path[i];
    leaf_out[j] = 0;
    return mfs_resolve(start_dir, dirbuf);
}

int mfs_mkdir(int start_dir, const char *path) {
    char leaf[MFS_NAME_MAX];
    int p = mfs_resolve_parent(start_dir, path, leaf);
    if (p < 0 || g_inodes[p].type != FT_DIR || leaf[0] == 0) return -1;
    int ex = mfs_find_child(p, leaf);
    if (ex >= 0) return ex;
    int ino = mfs_alloc_inode();
    if (ino < 0) return -1;
    g_inodes[ino].used = 1;
    g_inodes[ino].type = FT_DIR;
    g_inodes[ino].parent = p;
    k_strncpy(g_inodes[ino].name, leaf, MFS_NAME_MAX);
    return ino;
}

int mfs_create(int start_dir, const char *path, int ftype) {
    char leaf[MFS_NAME_MAX];
    int p = mfs_resolve_parent(start_dir, path, leaf);
    if (p < 0 || g_inodes[p].type != FT_DIR || leaf[0] == 0) return -1;
    int ex = mfs_find_child(p, leaf);
    if (ex >= 0) {
        if (g_inodes[ex].type == FT_DIR) return -1;
        mfs_truncate(ex);
        g_inodes[ex].type = ftype;
        g_inodes[ex].entry_fn = 0;
        return ex;
    }
    int ino = mfs_alloc_inode();
    if (ino < 0) return -1;
    g_inodes[ino].used = 1;
    g_inodes[ino].type = ftype;
    g_inodes[ino].parent = p;
    k_strncpy(g_inodes[ino].name, leaf, MFS_NAME_MAX);
    return ino;
}

int mfs_install_bin(const char *name, int entry_fn) {
    int bdir = mfs_resolve(0, "/bin");
    if (bdir < 0) return -1;
    int ino = mfs_find_child(bdir, name);
    if (ino >= 0 && g_inodes[ino].entry_fn == 0 && g_inodes[ino].size > 0) {
        /* Real standalone on-disk MEXE binary already present — do not overwrite! */
        return ino;
    }
    if (ino < 0) {
        ino = mfs_alloc_inode();
        if (ino < 0) return -1;
    }
    g_inodes[ino].used     = 1;
    g_inodes[ino].type     = FT_BIN;
    g_inodes[ino].parent   = bdir;
    g_inodes[ino].size     = 4;
    g_inodes[ino].entry_fn = entry_fn;
    k_strncpy(g_inodes[ino].name, name, MFS_NAME_MAX);
    return ino;
}

int mfs_write_text(int start_dir, const char *path, const char *text) {
    int ino = mfs_create(start_dir, path, FT_FILE);
    if (ino < 0) return -1;
    int len = k_strlen(text);
    if (len > 0) mfs_write_bytes(ino, 0, text, len);
    return ino;
}

int mfs_append_text(int ino, const char *text) {
    if (ino <= 0 || !g_inodes[ino].used) return -1;
    int len = k_strlen(text);
    if (len > 0) mfs_write_bytes(ino, g_inodes[ino].size, text, len);
    return g_inodes[ino].size;
}

int mfs_unlink(int start_dir, const char *path) {
    int ino = mfs_resolve(start_dir, path);
    if (ino <= 0) return -1;
    if (g_inodes[ino].type == FT_DIR) {
        int i;
        for (i = 1; i < MFS_MAX_INODES; i++) {
            if (g_inodes[i].used && g_inodes[i].parent == ino) return -1;
        }
    }
    mfs_truncate(ino);
    inode_clear(ino);
    return 0;
}

int mfs_rename(int start_dir, const char *oldp, const char *newp) {
    int ino = mfs_resolve(start_dir, oldp);
    if (ino <= 0) return -1;
    char leaf[MFS_NAME_MAX];
    int pdir = mfs_resolve_parent(start_dir, newp, leaf);
    if (pdir < 0 || !leaf[0]) return -1;
    int ex = mfs_find_child(pdir, leaf);
    if (ex > 0 && ex != ino) mfs_unlink(pdir, leaf);
    g_inodes[ino].parent = pdir;
    k_strncpy(g_inodes[ino].name, leaf, MFS_NAME_MAX);
    return 0;
}

void mfs_pwd_str(int dir_ino, char *out) {
    if (dir_ino == 0) { out[0] = '/'; out[1] = 0; return; }
    int chain[8], depth = 0, cur = dir_ino;
    while (cur != 0 && depth < 8) { chain[depth++] = cur; cur = g_inodes[cur].parent; }
    int pos = 0, i;
    for (i = depth - 1; i >= 0; i--) {
        out[pos++] = '/';
        char *nm = g_inodes[chain[i]].name;
        int j = 0;
        while (nm[j] && pos < 62) out[pos++] = nm[j++];
    }
    out[pos] = 0;
}

/* -------------------------------------------------------------------------- */
/* MFS3 Disk Sync & Mount (Superblock + Bitmap + 8-Sector Inode Table)        */
/* -------------------------------------------------------------------------- */
int mfs_sync(void) {
    if (!g_mfs_disk_mode) return -1;
    int base = g_boot_mfs_lba;
    int i, k;

    /* 1. Flush all dirty cached data blocks */
    for (i = 0; i < MFS_CACHE_SLOTS; i++) {
        if (g_cache_blk[i] >= 0 && g_cache_dirty[i]) {
            int *p = cache_slot_ptr(i);
            disk_write_sector(base + g_cache_blk[i], p);
            g_cache_dirty[i] = 0;
        }
    }

    /* 2. Write Superblock (sector +0) */
    int sb[MFS_BLK_WORDS];
    for (i = 0; i < MFS_BLK_WORDS; i++) sb[i] = 0;
    sb[0] = MFS3_MAGIC;
    sb[1] = g_mfs_total_blks;
    sb[2] = 1; /* bmp rel lba */
    sb[3] = 2; /* inode table rel lba (8 sectors: +2..+9) */
    sb[4] = 10; /* data blocks start */
    sb[5] = MFS_MAX_INODES;
    disk_write_sector(base + 0, sb);

    /* 3. Write Bitmap (sector +1) */
    for (i = 0; i < MFS_BLK_WORDS; i++) sb[i] = (i < MFS_BMP_WORDS) ? g_bmp[i] : 0;
    disk_write_sector(base + 1, sb);

    /* 4. Write Inode Table (96 inodes * 16 words = 6 sectors, +2..+7) */
    int saved = 0;
    int sec;
    for (sec = 0; sec < 6; sec++) {
        for (i = 0; i < 16; i++) {
            int ino = sec * 16 + i;
            int off = i * 16;
            int persist = g_inodes[ino].used && (g_inodes[ino].entry_fn == 0);
            if (persist && ino > 0) saved++;
            sb[off + 0] = persist ? 1 : 0;
            sb[off + 1] = persist ? g_inodes[ino].type : 0;
            sb[off + 2] = persist ? g_inodes[ino].parent : 0;
            sb[off + 3] = persist ? g_inodes[ino].size : 0;
            for (k = 0; k < MFS_DIRECT_BLKS; k++) sb[off + 4 + k] = persist ? g_inodes[ino].direct[k] : -1;
            sb[off + 10] = persist ? g_inodes[ino].indirect : -1;
            sb[off + 11] = 0;
            for (k = 0; k < 4; k++) {
                int w = 0;
                if (persist) {
                    w = ((g_inodes[ino].name[k * 4 + 0] & 255) << 24) |
                        ((g_inodes[ino].name[k * 4 + 1] & 255) << 16) |
                        ((g_inodes[ino].name[k * 4 + 2] & 255) << 8)  |
                        (g_inodes[ino].name[k * 4 + 3] & 255);
                }
                sb[off + 12 + k] = w;
            }
        }
        disk_write_sector(base + 2 + sec, sb);
    }
    return saved;
}

int mfs_mount(void) {
    if (g_boot_mfs_lba <= 0) return -1;
    int base = g_boot_mfs_lba;
    int sb[MFS_BLK_WORDS];
    vmm_map_win(BLK_WIN, TILE_BLK, 0);
    poke(BLK_LBA, base);
    poke(BLK_CMD, 1);
    if (peek(BLK_STATUS) != 0 || peek(BLK_BUF + 0) != MFS3_MAGIC) return -1;

    g_mfs_disk_mode  = 1;
    g_mfs_total_blks = peek(BLK_BUF + 1);
    if (g_mfs_total_blks <= 10 || g_mfs_total_blks > 1280) g_mfs_total_blks = 1280;

    cache_init();

    /* Load Bitmap (sector +1) */
    disk_read_sector(base + 1, sb);
    g_mfs_used_blks = 0;
    int i, k;
    for (i = 0; i < MFS_BMP_WORDS; i++) g_bmp[i] = sb[i];
    for (i = 0; i < g_mfs_total_blks; i++) if (bmp_is_set(i)) g_mfs_used_blks++;

    /* Preserve any resident MEXT /bin entries while loading disk inodes */
    for (i = 1; i < MFS_MAX_INODES; i++) {
        if (g_inodes[i].entry_fn == 0) inode_clear(i);
    }

    int loaded = 0, sec;
    for (sec = 0; sec < 6; sec++) {
        disk_read_sector(base + 2 + sec, sb);
        for (i = 0; i < 16; i++) {
            int ino = sec * 16 + i;
            int off = i * 16;
            if (!sb[off + 0]) continue;
            if (ino == 0) {
                g_inodes[0].used = 1; g_inodes[0].type = FT_DIR; g_inodes[0].parent = 0;
                g_inodes[0].name[0] = '/'; g_inodes[0].name[1] = 0;
                continue;
            }
            int dst_ino = ino;
            if (g_inodes[dst_ino].used && g_inodes[dst_ino].entry_fn != 0) {
                dst_ino = mfs_alloc_inode();
                if (dst_ino < 0) continue;
            }
            inode_clear(dst_ino);
            g_inodes[dst_ino].used     = 1;
            g_inodes[dst_ino].type     = sb[off + 1];
            g_inodes[dst_ino].parent   = sb[off + 2];
            g_inodes[dst_ino].size     = sb[off + 3];
            for (k = 0; k < MFS_DIRECT_BLKS; k++) g_inodes[dst_ino].direct[k] = sb[off + 4 + k];
            g_inodes[dst_ino].indirect = sb[off + 10];
            for (k = 0; k < 4; k++) {
                int w = sb[off + 12 + k];
                g_inodes[dst_ino].name[k * 4 + 0] = (w >> 24) & 255;
                g_inodes[dst_ino].name[k * 4 + 1] = (w >> 16) & 255;
                g_inodes[dst_ino].name[k * 4 + 2] = (w >> 8)  & 255;
                g_inodes[dst_ino].name[k * 4 + 3] = w & 255;
            }
            g_inodes[dst_ino].name[MFS_NAME_MAX - 1] = 0;
            loaded++;
        }
    }
    g_cwd = 0;
    return loaded;
}

void mfs_init_root(void) {
    int i;
    for (i = 0; i < MFS_MAX_INODES; i++) inode_clear(i);
    for (i = 0; i < MFS_BMP_WORDS; i++) g_bmp[i] = 0;
    cache_init();

    /* Try auto-mounting an existing MFS3 filesystem from Block Disk first! */
    if (mfs_mount() >= 0) return;

    /* Otherwise initialize a fresh MFS3 filesystem (disk-backed if BLK present, else RAM-disk) */
    g_mfs_disk_mode  = (g_boot_mfs_lba > 0 && (g_boot_tiles & 2)) ? 1 : 0;
    g_mfs_total_blks = g_mfs_disk_mode ? 1280 : MFS_CACHE_SLOTS;
    g_mfs_used_blks  = 0;
    if (g_mfs_disk_mode) {
        for (i = 0; i < 10; i++) bmp_set(i, 1); /* metadata blocks +0..+9 */
    }

    g_inodes[0].used = 1; g_inodes[0].type = FT_DIR; g_inodes[0].parent = 0;
    g_inodes[0].name[0] = '/'; g_inodes[0].name[1] = 0;
    g_cwd = 0;

    mfs_mkdir(0, "/bin");
    mfs_mkdir(0, "/etc");
    mfs_mkdir(0, "/src");
    mfs_mkdir(0, "/tmp");
    mfs_mkdir(0, "/dev");
    mfs_create(0, "/dev/null", FT_DEV);
    mfs_create(0, "/dev/console", FT_DEV);

    mfs_write_text(0, "/etc/hostname", "maynix\n");
    mfs_write_text(0, "/etc/motd", "Welcome to MAYNIX 1.0 (SMP + MFS3 Block Disk OS for MAYN)\n");
    mfs_write_text(0, "/etc/defs.h", "#define BASE 10\n");
    int wmc = mfs_write_text(0, "/etc/wm.conf", "width=640\nheight=480\ntaskbar=22\n");
    mfs_append_text(wmc, "bg=0x101828\nbar=0x1b2a44\naccent=0x3874cb\n");

    mfs_write_text(0, "/src/hello.c", "int main(){puts(\"Hello from MAYNIX!\\n\");return 0;}\n");
    int f_ino = mfs_write_text(0, "/src/fib.c", "int fib(int n){if(n<2)return n;return fib(n-1)+fib(n-2);}\n");
    mfs_append_text(f_ino, "int main(){int r=fib(10);putint(r);putc(10);return r;}\n");

    int o_ino = mfs_write_text(0, "/src/opt.c", "#define N 8\nint g_arr[8];\nint main(){int i;int s=0;\n");
    mfs_append_text(o_ino, "for(i=0;i<N;i++){g_arr[i]=(i*4)+(2+3*2);}\n");
    mfs_append_text(o_ino, "for(i=0;i<N;i++){s+=g_arr[i];}\n");
    mfs_append_text(o_ino, "putint(s);putc(10);return s;}\n");

    int b_ino = mfs_write_text(0, "/src/bank.c", "int main(){int b=bank_alloc();int p=bank_map(0,b);int i;int s=0;\n");
    mfs_append_text(b_ino, "for(i=0;i<16;i++){poke(p+i,i*i);}\n");
    mfs_append_text(b_ino, "for(i=0;i<16;i++){s+=peek(p+i);}\n");
    mfs_append_text(b_ino, "bank_free(b);putint(s);putc(10);return s;}\n");

    mfs_write_text(0, "/src/add.s", ".const A 19\nmain:\n    A ~> RA\n    ADD #RA, 23, RA\n    RET\n");

    int fc = mfs_write_text(0, "/src/full_c.c",
        "#include \"/etc/defs.h\"\ntypedef struct{int x;int y;}pt;\nenum{K=5};\nint g[]={1,2,3};\n");
    mfs_append_text(fc, "int main(){pt p;pt *q=&p;p.x=BASE;q->y=K+sizeof(pt);\n");
    mfs_append_text(fc, "int r=0;int i=0;do{r+=g[i++];}while(i<3);\n");
    mfs_append_text(fc, "switch(r){case 6:r+=q->x+q->y;break;default:r=0;}\n");
    mfs_append_text(fc, "r=(r>20&&1)?r:0;putint(r);putc(10);return r;}\n");

    int bf = mfs_write_text(0, "/src/bigfs.c",
        "char b[64];int main(){int fd=open(\"/tmp/big.dat\",13);int i,j,n=0,s=0;\n");
    mfs_append_text(bf, "for(i=0;i<32;i++){for(j=0;j<64;j++){b[j]=65+((i+j)&15);}write(fd,b,64);}\n");
    mfs_append_text(bf, "close(fd);fd=open(\"/tmp/big.dat\",0);\n");
    mfs_append_text(bf, "while((j=read(fd,b,64))>0){n+=j;for(i=0;i<j;i++){s+=b[i];}}\n");
    mfs_append_text(bf, "close(fd);putint(n);putc(32);putint(s);putc(10);return n;}\n");

    /* Import pre-packed standalone /bin MEXE/MEX2 apps from MXAP bundle (LBA 1900) */
    if (g_mfs_disk_mode) {
        int dir[MFS_BLK_WORDS];
        disk_read_sector(1900, dir);
        if (dir[0] == 0x4D584150) {
            int napp = dir[1];
            if (napp > 24) napp = 24;
            int a;
            for (a = 0; a < napp; a++) {
                int off = 8 + a * 8;
                int alba = dir[off + 0];
                int awds = dir[off + 1];
                char path[24];
                path[0] = '/'; path[1] = 'b'; path[2] = 'i'; path[3] = 'n'; path[4] = '/';
                int k;
                for (k = 0; k < 4; k++) {
                    int w = dir[off + 2 + k];
                    path[5 + k * 4 + 0] = (w >> 24) & 255;
                    path[5 + k * 4 + 1] = (w >> 16) & 255;
                    path[5 + k * 4 + 2] = (w >> 8)  & 255;
                    path[5 + k * 4 + 3] = w & 255;
                }
                path[20] = 0;
                int aino = mfs_create(0, path, FT_BIN);
                if (aino > 0 && awds > 0) {
                    int pos = 0, sec_i = 0, sbuf[MFS_BLK_WORDS];
                    while (pos < awds) {
                        int chunk = (awds - pos < MFS_BLK_WORDS) ? (awds - pos) : MFS_BLK_WORDS;
                        disk_read_sector(alba + sec_i, sbuf);
                        mfs_write_at(aino, pos, sbuf, chunk);
                        pos += chunk;
                        sec_i++;
                    }
                }
            }
        }
    }
}
