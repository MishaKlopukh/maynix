#include "dma.h"
#include "../kernel/vmm.h"
#include "../kernel/res.h"

#define DMA_PORTAL_BASE (PORTAL_BASE + PORTAL_DMA * PORTAL_WORDS)
/* A process exiting on another core must not release an in-flight copy. */
#define DMA_OWNER (0x20000000 + hw_core_id())

static int dma_start(int cmd, int src_tile, int src, int dst_tile, int dst, int len) {
    if (len <= 0) return -1;
    int caps = cmd == DMA_COPY ? DMA_CAP_COPY : DMA_CAP_FILL;
    if (src_tile < TILE_SHRAM || dst_tile < TILE_SHRAM) caps |= DMA_CAP_LRAM;
    int unit = res_acquire_dma(caps, DMA_OWNER);
    if (unit < 0) return -1;
    int saved = portal_cfg_get(PORTAL_DMA);
    portal_map(PORTAL_DMA, TILE_DMA + unit, 0);
    if (peek(DMA_PORTAL_BASE + DMA_BUSY)) {
        portal_cfg_set(PORTAL_DMA, saved);
        res_release_unit(R_KIND_DMA, unit, DMA_OWNER);
        return -1;
    }
    poke(DMA_PORTAL_BASE + DMA_SRC_TILE, src_tile);
    poke(DMA_PORTAL_BASE + DMA_DST_TILE, dst_tile);
    poke(DMA_PORTAL_BASE + DMA_SRC, src);
    poke(DMA_PORTAL_BASE + DMA_DST, dst);
    poke(DMA_PORTAL_BASE + DMA_LEN, len);
    poke(DMA_PORTAL_BASE + DMA_CMD, cmd);
    portal_cfg_set(PORTAL_DMA, saved);
    return unit;
}

int drv_dma_start_copy(int src_tile, int src_off, int dst_tile, int dst_off, int len) {
    return dma_start(DMA_COPY, src_tile, src_off, dst_tile, dst_off, len);
}

void drv_dma_finish(int unit) {
    int saved = portal_cfg_get(PORTAL_DMA);
    portal_map(PORTAL_DMA, TILE_DMA + unit, 0);
    while (peek(DMA_PORTAL_BASE + DMA_BUSY)) {}
    poke(DMA_PORTAL_BASE + DMA_SRC_TILE, TILE_SHRAM);
    poke(DMA_PORTAL_BASE + DMA_DST_TILE, TILE_SHRAM);
    portal_cfg_set(PORTAL_DMA, saved);
    res_release_unit(R_KIND_DMA, unit, DMA_OWNER);
}

int drv_dma_fill(int dst_shram_off, int len, int val) {
    int unit = dma_start(DMA_FILL, TILE_SHRAM, val, TILE_SHRAM, dst_shram_off, len);
    if (unit < 0) return -1;
    drv_dma_finish(unit);
    return 0;
}

int drv_dma_tile_copy(int src_tile, int src_off, int dst_tile, int dst_off, int len) {
    int unit = drv_dma_start_copy(src_tile, src_off, dst_tile, dst_off, len);
    if (unit < 0) return -1;
    drv_dma_finish(unit);
    return 0;
}

int drv_dma_copy(int src_shram_off, int dst_shram_off, int len) {
    return drv_dma_tile_copy(TILE_SHRAM, src_shram_off, TILE_SHRAM, dst_shram_off, len);
}

int drv_dma_bank_copy(int src_bank, int dst_bank, int words) {
    return drv_dma_copy(vmm_bank_sh_off(src_bank), vmm_bank_sh_off(dst_bank), words);
}
