#ifndef MAYNIX_DRV_DMA_H
#define MAYNIX_DRV_DMA_H

#include "../kernel/vmm.h"
#include "../kernel/res.h"

/* ============================================================================
 * MAYNIX Hardware DMA Driver (Tile 0x500)
 * ============================================================================ */

static void drv_dma_wait(void) {
    while (peek(SCRATCH_BASE + 4) != 0) {}
}

static void drv_dma_fill(int dst_shram_off, int len, int val) {
    res_tile_claim(2, hw_core_id());
    vmm_map_win(SCRATCH_WIN, TILE_DMA, 0);
    poke(SCRATCH_BASE + 0, val);
    poke(SCRATCH_BASE + 1, dst_shram_off);
    poke(SCRATCH_BASE + 2, len);
    poke(SCRATCH_BASE + 3, 2); /* DMA_FILL */
    drv_dma_wait();
    res_tile_release(2);
}

static void drv_dma_copy(int src_shram_off, int dst_shram_off, int len) {
    res_tile_claim(2, hw_core_id());
    vmm_map_win(SCRATCH_WIN, TILE_DMA, 0);
    poke(SCRATCH_BASE + 0, src_shram_off);
    poke(SCRATCH_BASE + 1, dst_shram_off);
    poke(SCRATCH_BASE + 2, len);
    poke(SCRATCH_BASE + 3, 1); /* DMA_COPY */
    drv_dma_wait();
    res_tile_release(2);
}

static void drv_dma_bank_copy(int src_bank, int dst_bank, int words) {
    drv_dma_copy(src_bank * VMM_BANK_WORDS, dst_bank * VMM_BANK_WORDS, words);
}

#endif
