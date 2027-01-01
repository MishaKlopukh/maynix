/* ============================================================================
 * MFS3 — Block-Allocated Disk Filesystem & SHRAM LRU Block Cache (kernel/fs.c)
 * ============================================================================ */

#include "fs.h"
#include "../drivers/dma.h"

mfs_inode_t *g_inodes;
int g_cwd;
int g_mfs_total_blks;
int g_mfs_used_blks;
int g_mfs_disk_mode; /* 1=backed by Block Disk Tile 0x400, 0=SHRAM ramdisk */
int g_mfs_ino_lba;
int g_mfs_data_start;
int g_mfs_max_inodes;
int g_mfs_dirty;
int g_mfs_unclean;
static int g_mfs_sync_gen;
#define ACTIVE_CACHE_SLOTS ((g_hw.shram_words < 0x40000) ? 80 : MFS_CACHE_SLOTS)

/* Block allocation bitmap in SHRAM Bank 0 (512 words * 32 bits = 16,384 blocks!) */
static int *g_bmp;
static int g_fsck_bmp[MFS_BMP_WORDS];

static int mfs_sb_checksum(const int *sb) {
    int h = 0x13572468;
    int i;
    for (i = 0; i < 8; i++) {
        h = (h * 33 + (sb[i] & 0xFFFFFFFF)) & 0x7FFFFFFF;
    }
    return h;
}

int mfs_default_mode(int ftype) {
    if (ftype == FT_DIR)     return 0755;
    if (ftype == FT_BIN)     return 0755;
    if (ftype == FT_SYMLINK) return 0777;
    if (ftype == FT_DEV)     return 0666;
    if (ftype == FT_FIFO)    return 0644;
    return 0644;
}

int mfs_ino_mode(int ino) {
    if (ino < 0 || ino >= MFS_MAX_INODES || !g_inodes[ino].used) return 0;
    int m = g_inodes[ino].meta;
    if (m & MFS_META_VALID) return m & 0xFFF;
    return mfs_default_mode(g_inodes[ino].type);
}

int mfs_ino_uid(int ino) {
    if (ino < 0 || ino >= MFS_MAX_INODES || !g_inodes[ino].used) return 0;
    int m = g_inodes[ino].meta;
    if (m & MFS_META_VALID) return (m >> 12) & 255;
    return 0;
}

int mfs_ino_gid(int ino) {
    if (ino < 0 || ino >= MFS_MAX_INODES || !g_inodes[ino].used) return 0;
    int m = g_inodes[ino].meta;
    if (m & MFS_META_VALID) return (m >> 20) & 255;
    return 0;
}

void mfs_ino_get_name(int ino, char *out) {
    int k;
    for (k = 0; k < 4; k++) {
        int w = g_inodes[ino].name_w[k];
        out[k * 4 + 0] = (w >> 24) & 255;
        out[k * 4 + 1] = (w >> 16) & 255;
        out[k * 4 + 2] = (w >> 8)  & 255;
        out[k * 4 + 3] = w & 255;
    }
    out[MFS_NAME_MAX - 1] = 0;
}

void mfs_ino_set_name(int ino, const char *name) {
    char tmp[MFS_NAME_MAX];
    int k;
    for (k = 0; k < MFS_NAME_MAX; k++) tmp[k] = 0;
    strncpy(tmp, name, MFS_NAME_MAX);
    for (k = 0; k < 4; k++) {
        g_inodes[ino].name_w[k] = ((tmp[k * 4 + 0] & 255) << 24) |
                                  ((tmp[k * 4 + 1] & 255) << 16) |
                                  ((tmp[k * 4 + 2] & 255) << 8)  |
                                  (tmp[k * 4 + 3] & 255);
    }
}

/* The compact PTASK argv area is free on machines with large PTASKs.
 * The index fits in 0x0200..0x03ff (2 * 207 + 64 + 4 = 482 words).
 * Tag bits 0..15 hold the block, bit 16 is dirty, and bits 17..24 hold
 * the next slot in the hash bucket. An unused tag is -1. The LRU links
 * form a circular list, with previous and next in the low and high byte. */
#define MFS_CACHE_META_SH (SHRAM_BASE + 0x0200)
#define CACHE_BUCKETS 64
#define CACHE_NONE 255
#define CACHE_BLOCK 0xFFFF
#define CACHE_DIRTY (1 << 16)
#define CACHE_CHAIN 17

typedef struct {
    int tag[MFS_CACHE_SLOTS];
    int links[MFS_CACHE_SLOTS];
    int bucket[CACHE_BUCKETS];
    int oldest;
    int used;
    int dirty;
    int hint;
} mfs_cache_t;

static mfs_cache_t g_cache_lram;
static mfs_cache_t *g_cache;

static void mfs_bind_meta(void) {
    if (g_hw.shram_words >= 0x140000) g_cache = (mfs_cache_t *)MFS_CACHE_META_SH;
    else g_cache = &g_cache_lram;
}

static void mfs_used_set(int v) {
    g_mfs_used_blks = v;
    g_cache->used = v;
}

static void mfs_used_add(int d) {
    mfs_used_set(g_cache->used + d);
}

int mfs_used_blks_get(void) {
    return g_cache->used;
}

static void mfs_dirty_set(int v) {
    g_mfs_dirty = v;
    g_cache->dirty = v;
}

int mfs_is_dirty(void) {
    return g_cache->dirty;
}

static int mfs_hint_get(void) {
    return g_cache->hint;
}

static void mfs_hint_set(int v) {
    g_cache->hint = v;
}

void mfs_ap_attach(void) {
    vmm_map_win(SHRAM_WIN, TILE_SHRAM, 0);
    vmm_map_win(MFS_WIN, TILE_SHRAM, MFS_CACHE_SH_OFF);
    vmm_map_win(BLK_WIN, res_tile(MAYN_RES_STORAGE, 0), 0);
    g_inodes = (mfs_inode_t *)MFS_INO_BASE;
    g_bmp    = (int *)MFS_BMP_BASE;
    mfs_bind_meta();
}

static int *cache_slot_ptr(int slot) {
    vmm_map_win(MFS_WIN, TILE_SHRAM, MFS_CACHE_SH_OFF);
    return (int *)(MFS_WIN_BASE + slot * MFS_BLK_WORDS);
}

static void disk_read_sector(int lba, int *dst) {
    vmm_map_win(BLK_WIN, res_tile(MAYN_RES_STORAGE, 0), 0);
    poke(BLK_LBA, lba);
    poke(BLK_CMD, 1);
    int d = (int)dst;
    if (d >= MFS_WIN_BASE && d < MFS_WIN_BASE + MFS_CACHE_SLOTS * MFS_BLK_WORDS) {
        int off = MFS_CACHE_SH_OFF + (d - MFS_WIN_BASE);
        if (drv_dma_tile_copy(res_tile(MAYN_RES_STORAGE, 0), 0x100, TILE_SHRAM, off, MFS_BLK_WORDS) == 0) return;
    }
    int i;
    for (i = 0; i < MFS_BLK_WORDS; i++) dst[i] = peek(BLK_BUF + i);
}

static void disk_write_sector(int lba, const int *src) {
    vmm_map_win(BLK_WIN, res_tile(MAYN_RES_STORAGE, 0), 0);
    int s = (int)src;
    int copied = 0;
    if (s >= MFS_WIN_BASE && s < MFS_WIN_BASE + MFS_CACHE_SLOTS * MFS_BLK_WORDS) {
        int off = MFS_CACHE_SH_OFF + (s - MFS_WIN_BASE);
        copied = drv_dma_tile_copy(TILE_SHRAM, off, res_tile(MAYN_RES_STORAGE, 0), 0x100, MFS_BLK_WORDS) == 0;
    }
    if (!copied) {
        int i;
        for (i = 0; i < MFS_BLK_WORDS; i++) poke(BLK_BUF + i, src[i]);
    }
    poke(BLK_LBA, lba);
    poke(BLK_CMD, 2);
}

static void cache_init(void) {
    mfs_bind_meta();
    int i, n = ACTIVE_CACHE_SLOTS;
    for (i = 0; i < CACHE_BUCKETS; i++) g_cache->bucket[i] = CACHE_NONE;
    for (i = 0; i < n; i++) {
        int prev = i ? i - 1 : n - 1;
        int next = i + 1 == n ? 0 : i + 1;
        g_cache->tag[i] = -1;
        g_cache->links[i] = prev | (next << 8);
    }
    g_cache->oldest = 0;
}

/* Rotate the head on replacement. A hit in the middle must be spliced
 * out and placed just before the head (the most recently used end). */
static void cache_touch(int slot) {
    int *links = g_cache->links;
    int head = g_cache->oldest;
    int next = links[slot] >> 8;
    if (slot == head) {
        g_cache->oldest = next;
    } else if (next != head) {
        int prev = links[slot] & 255;
        int tail = links[head] & 255;
        links[prev] = (links[prev] & 255) | (next << 8);
        links[next] = (links[next] & ~255) | prev;
        links[tail] = (links[tail] & 255) | (slot << 8);
        links[head] = (links[head] & ~255) | slot;
        links[slot] = tail | (head << 8);
    }
}

static void cache_remove(int slot, int tag) {
    int bucket = tag & (CACHE_BUCKETS - 1);
    int i = g_cache->bucket[bucket];
    if (i == slot) {
        g_cache->bucket[bucket] = tag >> CACHE_CHAIN;
    } else {
        while ((g_cache->tag[i] >> CACHE_CHAIN) != slot) {
            i = g_cache->tag[i] >> CACHE_CHAIN;
        }
        g_cache->tag[i] = (g_cache->tag[i] & (CACHE_BLOCK | CACHE_DIRTY)) |
                          (tag & ~(CACHE_BLOCK | CACHE_DIRTY));
    }
}

static int *cache_get(int rel_blk, int mark_dirty, int zero_new) {
    if (rel_blk < 0 || rel_blk >= g_mfs_total_blks) return (int *)0;
    if (!g_mfs_disk_mode) {
        if (rel_blk >= ACTIVE_CACHE_SLOTS) return (int *)0;
        int *p = cache_slot_ptr(rel_blk);
        if (zero_new) memset(p, 0, MFS_BLK_WORDS);
        return p;
    }

    int bucket = rel_blk & (CACHE_BUCKETS - 1);
    int slot = g_cache->bucket[bucket];
    while (slot != CACHE_NONE) {
        int tag = g_cache->tag[slot];
        if ((tag & CACHE_BLOCK) == rel_blk) break;
        slot = tag >> CACHE_CHAIN;
    }

    int miss = slot == CACHE_NONE;
    if (miss) slot = g_cache->oldest;
    int *p = cache_slot_ptr(slot);
    if (miss) {
        int old = g_cache->tag[slot];
        if (old >= 0) {
            if (old & CACHE_DIRTY) disk_write_sector(g_boot_mfs_lba + (old & CACHE_BLOCK), p);
            cache_remove(slot, old);
        }
        if (!zero_new) disk_read_sector(g_boot_mfs_lba + rel_blk, p);
        g_cache->tag[slot] = rel_blk | (g_cache->bucket[bucket] << CACHE_CHAIN);
        g_cache->bucket[bucket] = slot;
    }
    cache_touch(slot);
    if (zero_new) memset(p, 0, MFS_BLK_WORDS);
    if (mark_dirty || zero_new) g_cache->tag[slot] |= CACHE_DIRTY;
    return p;
}

static int bmp_is_set(int blk) {
    return (g_bmp[blk >> 5] >> (blk & 31)) & 1;
}

static void bmp_set(int blk, int v) {
    int w = blk >> 5, b = 1 << (blk & 31);
    if (v) { if (!(g_bmp[w] & b)) { g_bmp[w] |= b; mfs_used_add(1); } }
    else   { if (g_bmp[w] & b)    { g_bmp[w] &= ~b; mfs_used_add(-1); } }
}

static int blk_alloc(void) {
    int start = g_mfs_disk_mode ? g_mfs_data_start : 0;
    int lim   = g_mfs_disk_mode ? g_mfs_total_blks : ACTIVE_CACHE_SLOTS;
    int hint = mfs_hint_get();
    if (hint < start || hint >= lim) { hint = start; mfs_hint_set(start); }
    int pass, b = hint, end = lim;
    for (pass = 0; pass < 2; pass++) {
        while (b < end) {
            if ((b & 31) == 0 && b + 32 <= end && (g_bmp[b >> 5] & 0xFFFFFFFF) == 0xFFFFFFFF) {
                b += 32;
                continue;
            }
            if (!bmp_is_set(b)) {
                bmp_set(b, 1);
                mfs_dirty_set(1);
                mfs_hint_set(b + 1);
                cache_get(b, 1, 1);
                return b;
            }
            b++;
        }
        end = hint;
        b = start;
    }
    return -1;
}

static void blk_free(int b) {
    int start = g_mfs_disk_mode ? g_mfs_data_start : 0;
    if (b >= start && b < g_mfs_total_blks) {
        bmp_set(b, 0);
        mfs_dirty_set(1);
        if (b < mfs_hint_get()) mfs_hint_set(b);
    }
}

/* Map logical block index `bidx` (0..65796) of inode `ino` to relative block number */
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
    int rel = bidx - MFS_DIRECT_BLKS;
    if (rel < MFS_BLK_WORDS) {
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
        int *ip = cache_get(ind, 0, 0);
        if (!ip) return -1;
        int b = ip[rel];
        if (b < 0 && create) {
            b = blk_alloc();
            if (b < 0) return -1;
            ip = cache_get(ind, 1, 0);
            ip[rel] = b;
        }
        return b;
    }
    int rel2 = rel - MFS_BLK_WORDS;
    int l1 = rel2 >> 8;
    int l2 = rel2 & 255;
    int ind2 = g_inodes[ino].indirect2;
    if (ind2 < 0) {
        if (!create) return -1;
        ind2 = blk_alloc();
        if (ind2 < 0) return -1;
        int *ip2 = cache_get(ind2, 1, 1);
        int i;
        for (i = 0; i < MFS_BLK_WORDS; i++) ip2[i] = -1;
        g_inodes[ino].indirect2 = ind2;
    }
    int *ip2 = cache_get(ind2, 0, 0);
    if (!ip2) return -1;
    int ind1 = ip2[l1];
    if (ind1 < 0) {
        if (!create) return -1;
        ind1 = blk_alloc();
        if (ind1 < 0) return -1;
        int *ip1_init = cache_get(ind1, 1, 1);
        int i;
        for (i = 0; i < MFS_BLK_WORDS; i++) ip1_init[i] = -1;
        ip2 = cache_get(ind2, 1, 0);
        ip2[l1] = ind1;
    }
    int *ip1 = cache_get(ind1, 0, 0);
    if (!ip1) return -1;
    int b = ip1[l2];
    if (b < 0 && create) {
        b = blk_alloc();
        if (b < 0) return -1;
        ip1 = cache_get(ind1, 1, 0);
        ip1[l2] = b;
    }
    return b;
}

static void free_ind_blk(int ind) {
    if (ind < 0) return;
    int *ip = cache_get(ind, 0, 0);
    if (ip) {
        int i;
        for (i = 0; i < MFS_BLK_WORDS; i++) {
            if (ip[i] >= 0) blk_free(ip[i]);
        }
    }
    blk_free(ind);
}

static void free_ind2_blk(int ind2) {
    if (ind2 < 0) return;
    int i;
    for (i = 0; i < MFS_BLK_WORDS; i++) {
        int *ip2 = cache_get(ind2, 0, 0);
        if (!ip2) break;
        int sub = ip2[i];
        if (sub >= 0) free_ind_blk(sub);
    }
    blk_free(ind2);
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
    free_ind_blk(g_inodes[ino].indirect);
    g_inodes[ino].indirect = -1;
    free_ind2_blk(g_inodes[ino].indirect2);
    g_inodes[ino].indirect2 = -1;
    g_inodes[ino].size = 0;
    mfs_dirty_set(1);
    return 0;
}

int mfs_truncate_len(int ino, int new_size) {
    if (ino <= 0 || ino >= MFS_MAX_INODES || !g_inodes[ino].used) return -1;
    if (new_size < 0) return -1;
    if (new_size == 0) return mfs_truncate(ino);
    int old_size = g_inodes[ino].size;
    if (new_size >= old_size) {
        g_inodes[ino].size = new_size;
        mfs_dirty_set(1);
        return 0;
    }
    /* Zero tail of partial last block */
    int last_off = new_size & 255;
    if (last_off != 0) {
        int last_bidx = new_size >> 8;
        int phys = mfs_inode_get_blk(ino, last_bidx, 0);
        if (phys >= 0) {
            int *p = cache_get(phys, 1, 0);
            if (p) {
                int k;
                for (k = last_off; k < MFS_BLK_WORDS; k++) p[k] = 0;
            }
        }
    }
    int keep_blks = (new_size + MFS_BLK_WORDS - 1) >> 8;
    int i;
    /* Direct blocks */
    for (i = keep_blks; i < MFS_DIRECT_BLKS; i++) {
        if (g_inodes[ino].direct[i] >= 0) {
            blk_free(g_inodes[ino].direct[i]);
            g_inodes[ino].direct[i] = -1;
        }
    }
    /* Single indirect block */
    int ind = g_inodes[ino].indirect;
    if (ind >= 0) {
        if (keep_blks <= MFS_DIRECT_BLKS) {
            free_ind_blk(ind);
            g_inodes[ino].indirect = -1;
        } else {
            int rel_keep = keep_blks - MFS_DIRECT_BLKS;
            if (rel_keep < MFS_BLK_WORDS) {
                int *ip = cache_get(ind, 1, 0);
                if (ip) {
                    for (i = rel_keep; i < MFS_BLK_WORDS; i++) {
                        if (ip[i] >= 0) { blk_free(ip[i]); ip[i] = -1; }
                    }
                }
            }
        }
    }
    /* Double indirect block */
    int ind2 = g_inodes[ino].indirect2;
    if (ind2 >= 0) {
        int base2 = MFS_DIRECT_BLKS + MFS_BLK_WORDS;
        if (keep_blks <= base2) {
            free_ind2_blk(ind2);
            g_inodes[ino].indirect2 = -1;
        } else {
            int rel2 = keep_blks - base2;
            int keep_l1 = rel2 >> 8;
            int keep_l2 = rel2 & 255;
            for (i = keep_l1; i < MFS_BLK_WORDS; i++) {
                int *ip2 = cache_get(ind2, 0, 0);
                if (!ip2) break;
                int sub = ip2[i];
                if (sub < 0) continue;
                if (i == keep_l1 && keep_l2 > 0) {
                    int *ip1 = cache_get(sub, 1, 0);
                    if (ip1) {
                        int j;
                        for (j = keep_l2; j < MFS_BLK_WORDS; j++) {
                            if (ip1[j] >= 0) { blk_free(ip1[j]); ip1[j] = -1; }
                        }
                    }
                } else {
                    free_ind_blk(sub);
                    ip2 = cache_get(ind2, 1, 0);
                    if (ip2) ip2[i] = -1;
                }
            }
        }
    }
    g_inodes[ino].size = new_size;
    mfs_dirty_set(1);
    return 0;
}

/* DMA uses physical SHRAM offsets. Only the executable loader supplies
 * a known slot mapping. Ordinary reads retain their virtual pointers. */
static int mfs_read_words(int ino, int off, int *out, int len, int dst_sh) {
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
        if (phys < 0) {
            int k;
            for (k = 0; k < chunk; k++) out[done + k] = 0;
            done += chunk;
            continue;
        }
        int *p = cache_get(phys, 0, 0);
        if (!p) break;
        int src_sh = MFS_CACHE_SH_OFF + ((int)p - MFS_WIN_BASE) + boff;
        if (dst_sh < 0 || chunk < 64 || drv_dma_copy(src_sh, dst_sh + done, chunk) < 0) {
            int k;
            for (k = 0; k < chunk; k++) out[done + k] = p[boff + k];
        }
        done += chunk;
    }
    return done;
}

int mfs_read_at(int ino, int off, int *out, int len) {
    return mfs_read_words(ino, off, out, len, -1);
}

int mfs_read_slot(int ino, int off, int slot_pos, int len) {
    int dst = g_win_off[USER_WIN_A] + slot_pos;
    if (g_win_tile[USER_WIN_A] != TILE_SHRAM || slot_pos < 0 || len < 0 ||
        dst < 0 || dst > g_hw.shram_words - len) return -1;
    return mfs_read_words(ino, off, (int *)(USER_WIN_A_BASE + slot_pos), len, dst);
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
    if (done > 0) mfs_dirty_set(1);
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
        if (phys < 0) {
            int k;
            for (k = 0; k < chunk; k++) out[done + k] = 0;
            done += chunk;
            continue;
        }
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
    if (done > 0) mfs_dirty_set(1);
    return done;
}

int mfs_is_bytes_file(int ino) {
    if (ino < 0 || ino >= MFS_MAX_INODES || !g_inodes[ino].used) return 0;
    int m = g_inodes[ino].meta;
    return (m & MFS_META_BYTES) != 0;
}

void mfs_set_bytes_file(int ino, int is_bytes) {
    if (ino < 0 || ino >= MFS_MAX_INODES || !g_inodes[ino].used) return;
    int m = g_inodes[ino].meta;
    if (is_bytes) {
        g_inodes[ino].meta = m | MFS_META_BYTES;
    } else {
        g_inodes[ino].meta = m & ~MFS_META_BYTES;
    }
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
    g_inodes[ino].indirect  = -1;
    g_inodes[ino].indirect2 = -1;
    g_inodes[ino].meta      = 0;
    for (i = 0; i < 4; i++) g_inodes[ino].name_w[i] = 0;
}

static int mfs_alloc_inode(void) {
    int i;
    for (i = 1; i < MFS_MAX_INODES; i++) {
        if (!g_inodes[i].used) { inode_clear(i); return i; }
    }
    return -1;
}

/* Per-core hints need no invalidation. Always recheck the live inode,
 * including its parent and full name, after rename, unlink or reuse. */
static int g_child_hint[64];

static int mfs_find_child(int dir_ino, const char *name) {
    int key = dir_ino, i;
    for (i = 0; name[i]; i++) key = (key * 33 + name[i]) & 63;
    int hint = g_child_hint[key];
    char nm[MFS_NAME_MAX];
    if (hint > 0 && g_inodes[hint].used && g_inodes[hint].parent == dir_ino) {
        mfs_ino_get_name(hint, nm);
        if (strcmp(nm, name) == 0) return hint;
    }
    for (i = 1; i < MFS_MAX_INODES; i++) {
        if (g_inodes[i].used && g_inodes[i].parent == dir_ino &&
            ((g_inodes[i].name_w[0] >> 24) & 255) == name[0]) {
            mfs_ino_get_name(i, nm);
            if (strcmp(nm, name) == 0) {
                g_child_hint[key] = i;
                return i;
            }
        }
    }
    return -1;
}

static int mfs_resolve_ex(int start_dir, const char *path, int follow_final, int depth) {
    if (depth > 8) return -40; /* -ELOOP */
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
        int tail = pos;
        while (path[tail] == '/') tail++;
        int is_last = (path[tail] == 0);
        if (strcmp(comp, ".") == 0) continue;
        if (strcmp(comp, "..") == 0) { cur = g_inodes[cur].parent; continue; }
        if (g_inodes[cur].type != FT_DIR) return -1;
        int next = mfs_find_child(cur, comp);
        if (next < 0) return -1;
        if (g_inodes[next].type == FT_SYMLINK && (!is_last || follow_final)) {
            char target[128];
            int tlen = mfs_read_bytes(next, 0, target, 127);
            if (tlen < 0) return -1;
            target[tlen] = 0;
            int resolved = mfs_resolve_ex(cur, target, 1, depth + 1);
            if (resolved < 0) return resolved;
            cur = resolved;
        } else {
            cur = next;
        }
    }
    return cur;
}

int mfs_resolve(int start_dir, const char *path) {
    return mfs_resolve_ex(start_dir, path, 1, 0);
}

int mfs_resolve_nofollow(int start_dir, const char *path) {
    return mfs_resolve_ex(start_dir, path, 0, 0);
}

static int mfs_resolve_parent(int start_dir, const char *path, char *leaf_out) {
    int len = strlen(path);
    while (len > 1 && path[len - 1] == '/') len--;
    int slash = -1, i;
    for (i = len - 1; i >= 0; i--) {
        if (path[i] == '/') { slash = i; break; }
    }
    if (slash < 0) {
        strncpy(leaf_out, path, MFS_NAME_MAX);
        return start_dir;
    }
    char dirbuf[128];
    int dlen = (slash == 0) ? 1 : slash;
    if (dlen > 127) dlen = 127;
    for (i = 0; i < dlen; i++) dirbuf[i] = path[i];
    dirbuf[dlen] = 0;
    int j = 0;
    for (i = slash + 1; i < len && j < MFS_NAME_MAX - 1; i++) leaf_out[j++] = path[i];
    leaf_out[j] = 0;
    return mfs_resolve(start_dir, dirbuf);
}

int mfs_symlink(int start_dir, const char *target, const char *linkpath) {
    if (!target || !linkpath || !target[0] || !linkpath[0]) return -1;
    char leaf[MFS_NAME_MAX];
    int p = mfs_resolve_parent(start_dir, linkpath, leaf);
    if (p < 0 || g_inodes[p].type != FT_DIR || leaf[0] == 0) return -1;
    if (mfs_find_child(p, leaf) >= 0) return -1;
    int ino = mfs_alloc_inode();
    if (ino < 0) return -1;
    g_inodes[ino].used = 1;
    g_inodes[ino].type = FT_SYMLINK;
    g_inodes[ino].parent = p;
    g_inodes[ino].meta = MFS_PACK_META(mfs_default_mode(FT_SYMLINK), 0, 0);
    mfs_ino_set_name(ino, leaf);
    int len = strlen(target);
    if (len > 127) len = 127;
    mfs_write_bytes(ino, 0, target, len);
    mfs_dirty_set(1);
    return ino;
}

int mfs_readlink(int start_dir, const char *path, char *out, int cap) {
    if (!path || !out || cap <= 1) return -1;
    int ino = mfs_resolve_nofollow(start_dir, path);
    if (ino < 0 || g_inodes[ino].type != FT_SYMLINK) return -1;
    int want = g_inodes[ino].size;
    if (want > cap - 1) want = cap - 1;
    int got = mfs_read_bytes(ino, 0, out, want);
    if (got < 0) return -1;
    out[got] = 0;
    return got;
}

int mfs_chmod(int start_dir, const char *path, int mode) {
    int ino = mfs_resolve(start_dir, path);
    if (ino < 0) return -1;
    int uid = mfs_ino_uid(ino);
    int gid = mfs_ino_gid(ino);
    g_inodes[ino].meta = MFS_PACK_META(mode & 0xFFF, uid, gid);
    mfs_dirty_set(1);
    return 0;
}

int mfs_chown(int start_dir, const char *path, int uid, int gid) {
    int ino = mfs_resolve(start_dir, path);
    if (ino < 0) return -1;
    int mode = mfs_ino_mode(ino);
    if (uid < 0) uid = mfs_ino_uid(ino);
    if (gid < 0) gid = mfs_ino_gid(ino);
    g_inodes[ino].meta = MFS_PACK_META(mode, uid, gid);
    mfs_dirty_set(1);
    return 0;
}

int mfs_check_perm(int ino, int uid, int gid, int want) {
    if (uid == 0) return 0;
    if (ino < 0 || ino >= MFS_MAX_INODES || !g_inodes[ino].used) return -1;
    int mode = mfs_ino_mode(ino);
    int bits;
    if (uid == mfs_ino_uid(ino))      bits = (mode >> 6) & 7;
    else if (gid == mfs_ino_gid(ino)) bits = (mode >> 3) & 7;
    else                              bits = mode & 7;
    return ((bits & want) == want) ? 0 : -13; /* -EACCES */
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
    g_inodes[ino].meta = MFS_PACK_META(mfs_default_mode(FT_DIR), 0, 0);
    mfs_ino_set_name(ino, leaf);
    mfs_dirty_set(1);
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
        g_inodes[ex].meta = MFS_PACK_META(mfs_default_mode(ftype), mfs_ino_uid(ex), mfs_ino_gid(ex));
        mfs_dirty_set(1);
        return ex;
    }
    int ino = mfs_alloc_inode();
    if (ino < 0) return -1;
    g_inodes[ino].used = 1;
    g_inodes[ino].type = ftype;
    g_inodes[ino].parent = p;
    g_inodes[ino].meta = MFS_PACK_META(mfs_default_mode(ftype), 0, 0);
    mfs_ino_set_name(ino, leaf);
    mfs_dirty_set(1);
    return ino;
}

int mfs_write_text(int start_dir, const char *path, const char *text) {
    int ino = mfs_create(start_dir, path, FT_FILE);
    if (ino < 0) return -1;
    int len = strlen(text);
    if (len > 0) mfs_write_bytes(ino, 0, text, len);
    return ino;
}

int mfs_append_text(int ino, const char *text) {
    if (ino <= 0 || !g_inodes[ino].used) return -1;
    int len = strlen(text);
    if (len > 0) mfs_write_bytes(ino, g_inodes[ino].size, text, len);
    return g_inodes[ino].size;
}

int mfs_unlink(int start_dir, const char *path) {
    int ino = mfs_resolve_nofollow(start_dir, path);
    if (ino <= 0) return -1;
    if (g_inodes[ino].type == FT_DIR) {
        int i;
        for (i = 1; i < MFS_MAX_INODES; i++) {
            if (g_inodes[i].used && g_inodes[i].parent == ino) return -1;
        }
    }
    mfs_truncate(ino);
    inode_clear(ino);
    mfs_dirty_set(1);
    return 0;
}

int mfs_rename(int start_dir, const char *oldp, const char *newp) {
    int ino = mfs_resolve_nofollow(start_dir, oldp);
    if (ino <= 0) return -1;
    char leaf[MFS_NAME_MAX];
    int pdir = mfs_resolve_parent(start_dir, newp, leaf);
    if (pdir < 0 || !leaf[0]) return -1;
    int ex = mfs_find_child(pdir, leaf);
    if (ex > 0 && ex != ino) mfs_unlink(pdir, leaf);
    g_inodes[ino].parent = pdir;
    mfs_ino_set_name(ino, leaf);
    mfs_dirty_set(1);
    return 0;
}

void mfs_pwd_str(int dir_ino, char *out) {
    if (dir_ino == 0) { out[0] = '/'; out[1] = 0; return; }
    int chain[16], depth = 0, cur = dir_ino;
    while (cur != 0 && depth < 16) { chain[depth++] = cur; cur = g_inodes[cur].parent; }
    int pos = 0, i;
    char nm[MFS_NAME_MAX];
    for (i = depth - 1; i >= 0; i--) {
        out[pos++] = '/';
        mfs_ino_get_name(chain[i], nm);
        int j = 0;
        while (nm[j] && pos < 126) out[pos++] = nm[j++];
    }
    out[pos] = 0;
}

/* -------------------------------------------------------------------------- */
/* MFS3+ Disk Sync, Mount & fsck (Superblock + Bitmap + Inode Table)          */
/* -------------------------------------------------------------------------- */
static void fsck_mark_blk(int b, fsck_info_t *info) {
    int start = g_mfs_disk_mode ? g_mfs_data_start : 0;
    int lim = g_mfs_disk_mode ? g_mfs_total_blks : ACTIVE_CACHE_SLOTS;
    if (b < start || b >= lim) {
        info->bad_ptrs++;
        return;
    }
    int w = b >> 5, bit = 1 << (b & 31);
    if (g_fsck_bmp[w] & bit) {
        info->dup_blks++;
    } else {
        g_fsck_bmp[w] |= bit;
        info->blocks_used++;
    }
}

int mfs_fsck(int repair, fsck_info_t *out) {
    fsck_info_t info;
    info.clean = 1;
    info.inodes_used = 0;
    info.blocks_used = 0;
    info.bad_ptrs = 0;
    info.dup_blks = 0;
    info.orphans = 0;
    info.bmp_fixes = 0;
    info.sb_bad = g_mfs_unclean ? 1 : 0;

    int i, k;
    for (i = 0; i < MFS_BMP_WORDS; i++) g_fsck_bmp[i] = 0;
    if (g_mfs_disk_mode) {
        for (i = 0; i < g_mfs_data_start && i < g_mfs_total_blks; i++) {
            g_fsck_bmp[i >> 5] |= (1 << (i & 31));
            info.blocks_used++;
        }
    }

    int max_ino = (g_mfs_max_inodes > 0 && g_mfs_max_inodes <= MFS_MAX_INODES) ? g_mfs_max_inodes : MFS_MAX_INODES;
    for (i = 0; i < max_ino; i++) {
        if (!g_inodes[i].used) continue;
        info.inodes_used++;
        if (i > 0) {
            int p = g_inodes[i].parent;
            if (p < 0 || p >= max_ino || !g_inodes[p].used || g_inodes[p].type != FT_DIR) {
                info.orphans++;
                if (repair) g_inodes[i].parent = 0;
            }
        }
        for (k = 0; k < MFS_DIRECT_BLKS; k++) {
            int b = g_inodes[i].direct[k];
            if (b >= 0) fsck_mark_blk(b, &info);
        }
        int ind = g_inodes[i].indirect;
        if (ind >= 0) {
            int start = g_mfs_disk_mode ? g_mfs_data_start : 0;
            int lim = g_mfs_disk_mode ? g_mfs_total_blks : ACTIVE_CACHE_SLOTS;
            fsck_mark_blk(ind, &info);
            if (ind >= start && ind < lim) {
                int *ip = cache_get(ind, 0, 0);
                if (ip) {
                    int j;
                    for (j = 0; j < MFS_BLK_WORDS; j++) {
                        if (ip[j] >= 0) fsck_mark_blk(ip[j], &info);
                    }
                }
            }
        }
        int ind2 = g_inodes[i].indirect2;
        if (ind2 >= 0) {
            int start = g_mfs_disk_mode ? g_mfs_data_start : 0;
            int lim = g_mfs_disk_mode ? g_mfs_total_blks : ACTIVE_CACHE_SLOTS;
            fsck_mark_blk(ind2, &info);
            if (ind2 >= start && ind2 < lim) {
                int j1;
                for (j1 = 0; j1 < MFS_BLK_WORDS; j1++) {
                    int *ip2 = cache_get(ind2, 0, 0);
                    if (!ip2) break;
                    int sub = ip2[j1];
                    if (sub < 0) continue;
                    fsck_mark_blk(sub, &info);
                    if (sub >= start && sub < lim) {
                        int *ip1 = cache_get(sub, 0, 0);
                        if (ip1) {
                            int j2;
                            for (j2 = 0; j2 < MFS_BLK_WORDS; j2++) {
                                if (ip1[j2] >= 0) fsck_mark_blk(ip1[j2], &info);
                            }
                        }
                    }
                }
            }
        }
    }

    int lim = g_mfs_disk_mode ? g_mfs_total_blks : ACTIVE_CACHE_SLOTS;
    for (i = 0; i < lim; i++) {
        if ((i & 31) == 0 && g_fsck_bmp[i >> 5] == g_bmp[i >> 5]) {
            i += 31;
            continue;
        }
        int want = (g_fsck_bmp[i >> 5] >> (i & 31)) & 1;
        int have = bmp_is_set(i);
        if (want != have) {
            info.bmp_fixes++;
            if (repair) bmp_set(i, want);
        }
    }

    if (info.bad_ptrs || info.dup_blks || info.orphans || info.bmp_fixes || info.sb_bad) {
        info.clean = 0;
    }

    if (repair && !info.clean) {
        mfs_used_set(info.blocks_used);
        g_mfs_unclean = 0;
        if (g_mfs_disk_mode) mfs_sync();
    }

    if (out) memcpy(out, &info, (int)sizeof(fsck_info_t));
    return info.clean ? 0 : 1;
}

int mfs_sync(void) {
    if (!g_mfs_disk_mode) return -1;
    int base = g_boot_mfs_lba;
    int i, k;

    /* 1. Flush all dirty cached data blocks */
    for (i = 0; i < ACTIVE_CACHE_SLOTS; i++) {
        int tag = g_cache->tag[i];
        if (tag >= 0 && (tag & CACHE_DIRTY)) {
            int *p = cache_slot_ptr(i);
            disk_write_sector(base + (tag & CACHE_BLOCK), p);
            g_cache->tag[i] = tag & ~CACHE_DIRTY;
        }
    }

    /* 2. Write 2-Sector Bitmap (sectors +1..+2, 512 words = 16,384 blocks) */
    int sb[MFS_BLK_WORDS];
    int bsec;
    for (bsec = 0; bsec < MFS_BMP_SECS; bsec++) {
        for (i = 0; i < MFS_BLK_WORDS; i++) sb[i] = g_bmp[bsec * MFS_BLK_WORDS + i];
        disk_write_sector(base + 1 + bsec, sb);
    }

    /* 3. Write Inode Table (512 inodes * 16 words = 32 sectors, +3..+34) */
    int ino_lba = (g_mfs_ino_lba > 0) ? g_mfs_ino_lba : MFS_INO_LBA;
    int max_ino = (g_mfs_max_inodes > 0 && g_mfs_max_inodes <= MFS_MAX_INODES) ? g_mfs_max_inodes : MFS_MAX_INODES;
    int ino_secs = (max_ino + 15) >> 4;
    int saved = 0;
    int sec;
    for (sec = 0; sec < ino_secs; sec++) {
        for (i = 0; i < 16; i++) {
            int ino = sec * 16 + i;
            int off = i * 16;
            int persist = (ino < max_ino) ? g_inodes[ino].used : 0;
            if (persist && ino > 0) saved++;
            sb[off + 0] = persist ? 1 : 0;
            sb[off + 1] = persist ? g_inodes[ino].type : 0;
            sb[off + 2] = persist ? g_inodes[ino].parent : 0;
            sb[off + 3] = persist ? g_inodes[ino].size : 0;
            for (k = 0; k < MFS_DIRECT_BLKS; k++) sb[off + 4 + k] = persist ? g_inodes[ino].direct[k] : -1;
            sb[off + 9]  = persist ? g_inodes[ino].indirect : -1;
            sb[off + 10] = persist ? g_inodes[ino].indirect2 : -1;
            sb[off + 11] = persist ? g_inodes[ino].meta : 0;
            for (k = 0; k < 4; k++) sb[off + 12 + k] = persist ? g_inodes[ino].name_w[k] : 0;
        }
        disk_write_sector(base + ino_lba + sec, sb);
    }

    /* 4. Write Superblock LAST (sector +0) with clean flag, checksum & generation */
    for (i = 0; i < MFS_BLK_WORDS; i++) sb[i] = 0;
    sb[0] = MFS3_MAGIC;
    sb[1] = g_mfs_total_blks;
    sb[2] = 1;
    sb[3] = ino_lba;
    sb[4] = (g_mfs_data_start > 0) ? g_mfs_data_start : MFS_DATA_START;
    sb[5] = max_ino;
    sb[6] = MFS_BMP_SECS;
    sb[7] = 1; /* clean */
    sb[8] = mfs_sb_checksum(sb);
    sb[9] = ++g_mfs_sync_gen;
    disk_write_sector(base + 0, sb);

    mfs_dirty_set(0);
    g_mfs_unclean = 0;
    return saved;
}

int mfs_mount(void) {
    if (g_boot_mfs_lba <= 0) return -1;
    int base = g_boot_mfs_lba;
    int sb[MFS_BLK_WORDS];
    vmm_map_win(BLK_WIN, res_tile(MAYN_RES_STORAGE, 0), 0);
    poke(BLK_LBA, base);
    poke(BLK_CMD, 1);
    if (peek(BLK_STATUS) != 0 || peek(BLK_BUF + 0) != MFS3_MAGIC) return -1;

    int i;
    for (i = 0; i < 16; i++) sb[i] = peek(BLK_BUF + i);

    g_mfs_disk_mode  = 1;
    g_mfs_total_blks = sb[1];
    g_mfs_ino_lba    = (sb[3] > 0) ? sb[3] : MFS_INO_LBA;
    g_mfs_data_start = (sb[4] > 0) ? sb[4] : MFS_DATA_START;
    g_mfs_max_inodes = (sb[5] > 0 && sb[5] <= MFS_MAX_INODES) ? sb[5] : MFS_MAX_INODES;
    if (g_mfs_total_blks <= g_mfs_data_start || g_mfs_total_blks > MFS_DISK_BLKS) {
        g_mfs_total_blks = MFS_DISK_BLKS;
    }

    g_mfs_unclean = 0;
    if (sb[7] != 0 || sb[8] != 0) {
        if (sb[7] == 0) g_mfs_unclean = 1;
        if (sb[8] != mfs_sb_checksum(sb)) g_mfs_unclean = 1;
    }
    g_mfs_sync_gen = sb[9];

    cache_init();

    /* Load 2-Sector Bitmap (sectors +1..+2) */
    mfs_used_set(0);
    int k, bsec;
    for (bsec = 0; bsec < MFS_BMP_SECS; bsec++) {
        disk_read_sector(base + 1 + bsec, sb);
        for (i = 0; i < MFS_BLK_WORDS; i++) g_bmp[bsec * MFS_BLK_WORDS + i] = sb[i];
    }
    int ub = 0;
    /* Count full bitmap words in one step, including on MAYN64 where
     * only the low 32 bits of a bitmap word are significant. */
    for (i = 0; i + 32 <= g_mfs_total_blks; i += 32) {
        unsigned int bits = g_bmp[i >> 5] & 0xFFFFFFFF;
        if (bits == 0xFFFFFFFF) ub += 32;
        else while (bits) { bits &= bits - 1; ub++; }
    }
    for (; i < g_mfs_total_blks; i++) if (bmp_is_set(i)) ub++;
    mfs_used_set(ub);
    mfs_hint_set(g_mfs_data_start);

    /* Clear inodes before loading disk table */
    for (i = 1; i < MFS_MAX_INODES; i++) {
        inode_clear(i);
    }

    int ino_secs = (g_mfs_max_inodes + 15) >> 4;
    int loaded = 0, sec;
    for (sec = 0; sec < ino_secs; sec++) {
        disk_read_sector(base + g_mfs_ino_lba + sec, sb);
        for (i = 0; i < 16; i++) {
            int ino = sec * 16 + i;
            if (ino >= g_mfs_max_inodes) break;
            int off = i * 16;
            if (!sb[off + 0]) continue;
            if (ino == 0) {
                g_inodes[0].used = 1; g_inodes[0].type = FT_DIR; g_inodes[0].parent = 0;
                g_inodes[0].meta = sb[off + 11] ? sb[off + 11] : MFS_PACK_META(0755, 0, 0);
                mfs_ino_set_name(0, "/");
                continue;
            }
            g_inodes[ino].used      = 1;
            g_inodes[ino].type      = sb[off + 1];
            g_inodes[ino].parent    = sb[off + 2];
            g_inodes[ino].size      = sb[off + 3];
            for (k = 0; k < MFS_DIRECT_BLKS; k++) g_inodes[ino].direct[k] = sb[off + 4 + k];
            g_inodes[ino].indirect  = sb[off + 9];
            g_inodes[ino].indirect2 = sb[off + 10];
            g_inodes[ino].meta      = sb[off + 11] ? sb[off + 11]
                                                   : MFS_PACK_META(mfs_default_mode(sb[off + 1]), 0, 0);
            for (k = 0; k < 4; k++) g_inodes[ino].name_w[k] = sb[off + 12 + k];
            loaded++;
        }
    }
    g_cwd = 0;
    mfs_dirty_set(0);
    return loaded;
}

void mfs_init_root(void) {
    vmm_map_win(SHRAM_WIN, TILE_SHRAM, 0);
    g_inodes = (mfs_inode_t *)MFS_INO_BASE;
    g_bmp    = (int *)MFS_BMP_BASE;
    g_mfs_ino_lba    = MFS_INO_LBA;
    g_mfs_data_start = MFS_DATA_START;
    g_mfs_max_inodes = MFS_MAX_INODES;
    mfs_bind_meta();
    mfs_dirty_set(0);
    mfs_hint_set(0);
    g_mfs_unclean    = 0;
    g_mfs_sync_gen   = 0;
    int i;
    inode_clear(0);

    /* Auto-mount pre-formatted or persisted MFS3 volume from Block Disk! */
    if (mfs_mount() >= 0) return;

    /* Only fresh volumes need a blank bitmap and empty inode table here. */
    for (i = 1; i < MFS_MAX_INODES; i++) inode_clear(i);
    for (i = 0; i < MFS_BMP_WORDS; i++) g_bmp[i] = 0;
    cache_init();
    g_mfs_disk_mode  = (g_boot_mfs_lba > 0 && (g_hw.n_blks > 0)) ? 1 : 0;
    g_mfs_total_blks = g_mfs_disk_mode ? MFS_DISK_BLKS : ACTIVE_CACHE_SLOTS;
    mfs_used_set(0);
    if (g_mfs_disk_mode) {
        for (i = 0; i < g_mfs_data_start; i++) bmp_set(i, 1);
    }

    g_inodes[0].used = 1; g_inodes[0].type = FT_DIR; g_inodes[0].parent = 0;
    g_inodes[0].meta = MFS_PACK_META(0755, 0, 0);
    mfs_ino_set_name(0, "/");
    g_cwd = 0;

    mfs_mkdir(0, "/bin");
    mfs_mkdir(0, "/etc");
    mfs_mkdir(0, "/tmp");
    mfs_mkdir(0, "/dev");
    mfs_create(0, "/dev/null", FT_DEV);
    mfs_create(0, "/dev/console", FT_DEV);
    mfs_create(0, "/dev/tty", FT_DEV);
    mfs_create(0, "/dev/stdin", FT_DEV);
    mfs_create(0, "/dev/stdout", FT_DEV);
    mfs_create(0, "/dev/stderr", FT_DEV);

    mfs_write_text(0, "/etc/hostname", "maynix\n");
    mfs_write_text(0, "/etc/motd", "Welcome to MAYNIX 1.0 (SMP + MFS3 Block Disk OS for MAYN)\n");
}
