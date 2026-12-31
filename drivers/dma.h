#ifndef MAYNIX_DRV_DMA_H
#define MAYNIX_DRV_DMA_H

/* Call with interrupts masked. A successful submission owns its controller
 * until finish. Synchronous helpers return zero on success, -1 if unavailable. */
int  drv_dma_start_copy(int src_tile, int src_off, int dst_tile, int dst_off, int len);
void drv_dma_finish(int unit);
int  drv_dma_fill(int dst_shram_off, int len, int val);
int  drv_dma_copy(int src_shram_off, int dst_shram_off, int len);
int  drv_dma_tile_copy(int src_tile, int src_off, int dst_tile, int dst_off, int len);
int  drv_dma_bank_copy(int src_bank, int dst_bank, int words);

#endif
