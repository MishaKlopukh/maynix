#include "dma.h"
#include "../kernel/vmm.h"
#include "../kernel/res.h"

void drv_dma_wait(void) {
    while (peek(SCRATCH_BASE + 4) != 0) {}
}

void drv_dma_fill(int dst_shram_off, int len, int val) {
    res_tile_claim(2, hw_core_id());
    vmm_map_win(SCRATCH_WIN, TILE_DMA, 0);
    poke(SCRATCH_BASE + 0, val);
    poke(SCRATCH_BASE + 1, dst_shram_off);
    poke(SCRATCH_BASE + 2, len);
    poke(SCRATCH_BASE + 3, 2);
    drv_dma_wait();
    res_tile_release(2);
}

void drv_dma_copy(int src_shram_off, int dst_shram_off, int len) {
    res_tile_claim(2, hw_core_id());
    vmm_map_win(SCRATCH_WIN, TILE_DMA, 0);
    poke(SCRATCH_BASE + 0, src_shram_off);
    poke(SCRATCH_BASE + 1, dst_shram_off);
    poke(SCRATCH_BASE + 2, len);
    poke(SCRATCH_BASE + 3, 1);
    drv_dma_wait();
    res_tile_release(2);
}

void drv_dma_bank_copy(int src_bank, int dst_bank, int words) {
    drv_dma_copy(vmm_bank_sh_off(src_bank), vmm_bank_sh_off(dst_bank), words);
}
