#include "dma.h"
#include "../kernel/vmm.h"
#include "../kernel/res.h"

#define DMA_PORTAL_BASE (0x0E00 + PORTAL_DMA * 32)

void drv_dma_wait(void) {
    while (peek(DMA_PORTAL_BASE + 4) != 0) {}
}

void drv_dma_fill(int dst_shram_off, int len, int val) {
    res_tile_claim(2, hw_core_id());
    portal_map(PORTAL_DMA, TILE_DMA, 0);
    poke(DMA_PORTAL_BASE + 0, val);
    poke(DMA_PORTAL_BASE + 1, dst_shram_off);
    poke(DMA_PORTAL_BASE + 2, len);
    poke(DMA_PORTAL_BASE + 3, 2);
    drv_dma_wait();
    portal_unmap(PORTAL_DMA);
    res_tile_release(2);
}

void drv_dma_copy(int src_shram_off, int dst_shram_off, int len) {
    res_tile_claim(2, hw_core_id());
    portal_map(PORTAL_DMA, TILE_DMA, 0);
    poke(DMA_PORTAL_BASE + 0, src_shram_off);
    poke(DMA_PORTAL_BASE + 1, dst_shram_off);
    poke(DMA_PORTAL_BASE + 2, len);
    poke(DMA_PORTAL_BASE + 3, 1);
    drv_dma_wait();
    portal_unmap(PORTAL_DMA);
    res_tile_release(2);
}

void drv_dma_bank_copy(int src_bank, int dst_bank, int words) {
    drv_dma_copy(vmm_bank_sh_off(src_bank), vmm_bank_sh_off(dst_bank), words);
}
