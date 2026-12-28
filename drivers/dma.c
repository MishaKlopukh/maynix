#include "dma.h"
#include "../kernel/vmm.h"
#include "../kernel/res.h"

#define DMA_PORTAL_BASE (0x0E00 + PORTAL_DMA * 32)

void drv_dma_wait(void) {
    while (peek(DMA_PORTAL_BASE + 4) != 0) {}
}

void drv_dma_fill(int dst_shram_off, int len, int val) {
    int owner = hw_core_id() + 1;
    int unit = res_acquire_unit(6, owner);
    if (unit < 0) unit = 0;
    portal_map(PORTAL_DMA, TILE_DMA + unit, 0);
    poke(DMA_PORTAL_BASE + 0, val);
    poke(DMA_PORTAL_BASE + 1, dst_shram_off);
    poke(DMA_PORTAL_BASE + 2, len);
    poke(DMA_PORTAL_BASE + 3, 2);
    drv_dma_wait();
    portal_unmap(PORTAL_DMA);
    res_release_unit(6, unit, owner);
}

void drv_dma_tile_copy(int src_tile, int src_off, int dst_tile, int dst_off, int len) {
    int owner = hw_core_id() + 1;
    int unit = res_acquire_unit(6, owner);
    if (unit < 0) unit = 0;
    portal_map(PORTAL_DMA, TILE_DMA + unit, 0);
    poke(DMA_PORTAL_BASE + 6, src_tile);
    poke(DMA_PORTAL_BASE + 7, dst_tile);
    poke(DMA_PORTAL_BASE + 0, src_off);
    poke(DMA_PORTAL_BASE + 1, dst_off);
    poke(DMA_PORTAL_BASE + 2, len);
    poke(DMA_PORTAL_BASE + 3, 1);
    drv_dma_wait();
    poke(DMA_PORTAL_BASE + 6, TILE_SHRAM);
    poke(DMA_PORTAL_BASE + 7, TILE_SHRAM);
    portal_unmap(PORTAL_DMA);
    res_release_unit(6, unit, owner);
}

void drv_dma_copy(int src_shram_off, int dst_shram_off, int len) {
    drv_dma_tile_copy(TILE_SHRAM, src_shram_off, TILE_SHRAM, dst_shram_off, len);
}

void drv_dma_bank_copy(int src_bank, int dst_bank, int words) {
    drv_dma_copy(vmm_bank_sh_off(src_bank), vmm_bank_sh_off(dst_bank), words);
}
