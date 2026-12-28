#ifndef MAYNIX_DRV_DMA_H
#define MAYNIX_DRV_DMA_H

void drv_dma_wait(void);
void drv_dma_fill(int dst_shram_off, int len, int val);
void drv_dma_copy(int src_shram_off, int dst_shram_off, int len);
void drv_dma_tile_copy(int src_tile, int src_off, int dst_tile, int dst_off, int len);
void drv_dma_bank_copy(int src_bank, int dst_bank, int words);

#endif
