#include "res.h"

int g_boot_stage;
int g_boot_tiles;
int g_boot_mfs_lba;
int g_boot_kern_words;
int g_boot_cycles;
int g_boot_cc_lba;
int g_boot_cc_secs;
int g_boot_as_lba;
int g_boot_as_secs;
int g_boot_ld_lba;
int g_boot_ld_secs;
int g_tile_owner[RES_NUM_TILES];
hwinfo_t g_hw;

void res_lock(void) {
    while (peek(SHRAM_LOCK) != 0) {}
}

void res_unlock(void) {
    poke(SHRAM_LOCK, 0);
}

static void res_probe_hw(void) {
    g_hw.arch_bits   = hw_is_64bit() ? 64 : 32;
    g_hw.n_cores     = hw_core_count();
    g_hw.n_mailboxes = 2;
    g_hw.n_uarts     = 1;
    g_hw.n_blks      = (g_boot_tiles & 2) ? 1 : 0;
    g_hw.n_divs      = (g_boot_tiles & 8) ? 1 : 0;
    g_hw.n_fpus      = (g_boot_tiles & 16) ? 1 : 0;
    g_hw.n_xalus     = 0;
    g_hw.has_dma     = (g_boot_tiles & 4) ? 1 : 0;
    g_hw.has_fb      = (g_boot_tiles & 32) ? 1 : 0;
    g_hw.has_ps2     = (g_boot_tiles & 64) ? 1 : 0;
    g_hw.shram_words = 65536;
    g_hw.lram_words  = 65536;
    g_hw.fb_w        = 640;
    g_hw.fb_h        = 480;

    /* Probe SoC Discovery Registers on CoreCtrl 0 (Tile 0x380, offsets 8..13) */
    vmm_map_win(SCRATCH_WIN, TILE_CORE_CTRL0, 0);
    if (peek(SCRATCH_BASE + 8) == MSOC_MAGIC) {
        int r9  = peek(SCRATCH_BASE + 9);
        int r10 = peek(SCRATCH_BASE + 10);
        int r11 = peek(SCRATCH_BASE + 11);
        int r12 = peek(SCRATCH_BASE + 12);
        int r13 = peek(SCRATCH_BASE + 13);
        g_hw.n_cores     = r9 & 255;
        g_hw.n_mailboxes = (r9 >> 8) & 255;
        g_hw.n_uarts     = (r9 >> 16) & 255;
        g_hw.n_blks      = (r9 >> 24) & 255;
        g_hw.n_divs      = r10 & 255;
        g_hw.n_fpus      = (r10 >> 8) & 255;
        g_hw.n_xalus     = (r10 >> 16) & 255;
        int flg          = (r10 >> 24) & 255;
        g_hw.has_dma     = (flg & 1) ? 1 : 0;
        g_hw.has_fb      = (flg & 2) ? 1 : 0;
        g_hw.has_ps2     = (flg & 4) ? 1 : 0;
        if (r11 > 0) g_hw.shram_words = r11;
        if (r12 > 0) g_hw.lram_words  = r12;
        if ((r13 & 0xFFFF) > 0) g_hw.fb_w = r13 & 0xFFFF;
        if (((r13 >> 16) & 0xFFFF) > 0) g_hw.fb_h = (r13 >> 16) & 0xFFFF;
    }
}

void res_init(void) {
    int i;
    for (i = 0; i < RES_NUM_TILES; i++) g_tile_owner[i] = -1;
    vmm_map_win(SHRAM_WIN, TILE_SHRAM, 0);
    for (i = 0; i < 32; i++) poke(RES_POOL_BASE + i, 0);

    if (peek(SHRAM_BASE + 0) == MXBI_MAGIC) {
        g_boot_tiles      = peek(SHRAM_BASE + 3);
        g_boot_mfs_lba    = peek(SHRAM_BASE + 4);
        g_boot_kern_words = peek(SHRAM_BASE + 5);
        g_boot_stage      = peek(SHRAM_BASE + 6);
        g_boot_cycles     = peek(SHRAM_BASE + 7);
        g_boot_cc_lba     = peek(SHRAM_BASE + 8);
        g_boot_cc_secs    = peek(SHRAM_BASE + 9);
        g_boot_as_lba     = peek(SHRAM_BASE + 10);
        g_boot_as_secs    = peek(SHRAM_BASE + 11);
        g_boot_ld_lba     = peek(SHRAM_BASE + 12);
        g_boot_ld_secs    = peek(SHRAM_BASE + 13);
    } else {
        g_boot_stage      = 0;
        g_boot_tiles      = 255;
        g_boot_mfs_lba    = 0;
        g_boot_kern_words = 0;
        g_boot_cycles     = hw_cycles();
        g_boot_cc_lba     = 0;
        g_boot_cc_secs    = 0;
        g_boot_as_lba     = 0;
        g_boot_as_secs    = 0;
        g_boot_ld_lba     = 0;
        g_boot_ld_secs    = 0;
    }
    res_probe_hw();
}

int res_tile_claim(int tile_idx, int cid) {
    if (tile_idx < 0 || tile_idx >= RES_NUM_TILES) return -1;
    res_lock();
    if (g_tile_owner[tile_idx] != -1 && g_tile_owner[tile_idx] != cid) {
        res_unlock();
        return -1;
    }
    g_tile_owner[tile_idx] = cid;
    res_unlock();
    return 0;
}

void res_tile_release(int tile_idx) {
    if (tile_idx < 0 || tile_idx >= RES_NUM_TILES) return;
    res_lock();
    g_tile_owner[tile_idx] = -1;
    res_unlock();
}

static int res_kind_limit(int kind) {
    int n = 0;
    if (kind == R_KIND_DIV)       n = g_hw.n_divs;
    else if (kind == R_KIND_FPU)  n = g_hw.n_fpus;
    else if (kind == R_KIND_XALU) n = g_hw.n_xalus;
    else if (kind == R_KIND_DMA)  n = g_hw.has_dma ? 1 : 0;
    if (n > RES_MAX_UNITS) n = RES_MAX_UNITS;
    return n;
}

static int res_kind_base(int kind) {
    if (kind == R_KIND_DIV)  return RES_POOL_BASE + 0;
    if (kind == R_KIND_FPU)  return RES_POOL_BASE + 8;
    if (kind == R_KIND_XALU) return RES_POOL_BASE + 16;
    return RES_POOL_BASE + 24;
}

int res_acquire_unit(int kind, int pid) {
    int lim = res_kind_limit(kind);
    if (lim <= 0 || pid <= 0) return -1;
    int base = res_kind_base(kind);
    res_lock();
    int i;
    for (i = 0; i < lim; i++) {
        if (peek(base + i) == 0) {
            poke(base + i, pid);
            res_unlock();
            return i;
        }
    }
    res_unlock();
    return -1;
}

void res_release_unit(int kind, int unit_idx, int pid) {
    int lim = res_kind_limit(kind);
    if (unit_idx < 0 || unit_idx >= lim) return;
    int base = res_kind_base(kind);
    res_lock();
    if (pid <= 0 || peek(base + unit_idx) == pid) poke(base + unit_idx, 0);
    res_unlock();
}

/* Atomic all-or-nothing multi-resource acquisition (prevents deadlock!) */
int res_acquire_mask(int mask, int pid, int *out_div, int *out_fpu, int *out_xalu) {
    if (out_div)  *out_div  = -1;
    if (out_fpu)  *out_fpu  = -1;
    if (out_xalu) *out_xalu = -1;
    if (mask == 0) return 0;

    res_lock();
    int d = -1, f = -1, x = -1, dm = 0, i;
    if (mask & RES_DIV) {
        int lim = res_kind_limit(R_KIND_DIV);
        for (i = 0; i < lim; i++) if (peek(RES_POOL_BASE + i) == 0) { d = i; break; }
        if (d < 0) { res_unlock(); return -1; }
    }
    if (mask & RES_FPU) {
        int lim = res_kind_limit(R_KIND_FPU);
        for (i = 0; i < lim; i++) if (peek(RES_POOL_BASE + 8 + i) == 0) { f = i; break; }
        if (f < 0) { res_unlock(); return -1; }
    }
    if (mask & RES_XALU) {
        int lim = res_kind_limit(R_KIND_XALU);
        for (i = 0; i < lim; i++) if (peek(RES_POOL_BASE + 16 + i) == 0) { x = i; break; }
        if (x < 0) { res_unlock(); return -1; }
    }
    if (mask & RES_DMA) {
        if (!g_hw.has_dma || peek(RES_POOL_BASE + 24) != 0) { res_unlock(); return -1; }
        dm = 1;
    }
    if (d >= 0) poke(RES_POOL_BASE + d, pid);
    if (f >= 0) poke(RES_POOL_BASE + 8 + f, pid);
    if (x >= 0) poke(RES_POOL_BASE + 16 + x, pid);
    if (dm)     poke(RES_POOL_BASE + 24, pid);
    res_unlock();

    if (out_div)  *out_div  = d;
    if (out_fpu)  *out_fpu  = f;
    if (out_xalu) *out_xalu = x;
    return 0;
}

void res_release_pid(int pid) {
    if (pid <= 0) return;
    res_lock();
    int i;
    for (i = 0; i < 25; i++) {
        if (peek(RES_POOL_BASE + i) == pid) poke(RES_POOL_BASE + i, 0);
    }
    res_unlock();
}

int res_count_busy(int kind) {
    int lim = res_kind_limit(kind);
    int base = res_kind_base(kind);
    int i, cnt = 0;
    for (i = 0; i < lim; i++) if (peek(base + i) != 0) cnt++;
    return cnt;
}
