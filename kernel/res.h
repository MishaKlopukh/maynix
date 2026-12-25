#ifndef MAYNIX_RES_H
#define MAYNIX_RES_H

#include "../include/maynix/hw.h"
#include "vmm.h"

/* ============================================================================
 * MAYNIX BootInfo & Hardware Tile Resource Provisioning Manager (kernel/res.h)
 *   - Reads boot_info_t populated by Stage-2 Bootloader in SHRAM[0x0000..0x0007]
 *   - Manages shared hardware spinlock (SHRAM_LOCK = 0x1FFFF)
 *   - Tracks ownership & provisioning of shared SoC tiles across all cores
 * ============================================================================ */

#define MXBI_MAGIC     0x4D584249 /* "MXBI" */
#define RES_NUM_TILES  8

int g_boot_stage;
int g_boot_tiles;
int g_boot_mfs_lba;
int g_boot_kern_words;
int g_boot_cycles;

/* Tile ownership table (-1 = free, 0..N-1 = core_id) */
int g_tile_owner[RES_NUM_TILES];

static void res_lock(void) {
    while (peek(SHRAM_LOCK) != 0) {}
}

static void res_unlock(void) {
    poke(SHRAM_LOCK, 0);
}

static void res_init(void) {
    int i;
    for (i = 0; i < RES_NUM_TILES; i++) g_tile_owner[i] = -1;

    if (peek(SHRAM_BASE + 0) == MXBI_MAGIC) {
        g_boot_tiles      = peek(SHRAM_BASE + 3);
        g_boot_mfs_lba    = peek(SHRAM_BASE + 4);
        g_boot_kern_words = peek(SHRAM_BASE + 5);
        g_boot_stage      = peek(SHRAM_BASE + 6);
        g_boot_cycles     = peek(SHRAM_BASE + 7);
    } else {
        /* Direct boot (bypassed Stage-1/Stage-2): probe defaults */
        g_boot_stage      = 0;
        g_boot_tiles      = 255;
        g_boot_mfs_lba    = 0;
        g_boot_kern_words = 0;
        g_boot_cycles     = hw_cycles();
    }
}

static int res_tile_claim(int tile_idx, int cid) {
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

static void res_tile_release(int tile_idx) {
    if (tile_idx < 0 || tile_idx >= RES_NUM_TILES) return;
    res_lock();
    g_tile_owner[tile_idx] = -1;
    res_unlock();
}

#endif
