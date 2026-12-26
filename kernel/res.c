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
int g_boot_wrk_lba;
int g_boot_wrk_secs;
int g_tile_owner[RES_NUM_TILES];

void res_lock(void) {
    while (peek(SHRAM_LOCK) != 0) {}
}

void res_unlock(void) {
    poke(SHRAM_LOCK, 0);
}

void res_init(void) {
    int i;
    for (i = 0; i < RES_NUM_TILES; i++) g_tile_owner[i] = -1;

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
        g_boot_wrk_lba    = peek(SHRAM_BASE + 14);
        g_boot_wrk_secs   = peek(SHRAM_BASE + 15);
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
        g_boot_wrk_lba    = 0;
        g_boot_wrk_secs   = 0;
    }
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
