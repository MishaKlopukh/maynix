#ifndef MAYNIX_BLK_H
#define MAYNIX_BLK_H

#include "spi.h"

typedef struct {
    spi_dev_t *spi;
    int is64;
} blk_dev_t;

int blk_dev_init(blk_dev_t *blk, spi_dev_t *spi);
int blk_read(blk_dev_t *blk, int lba, int *dst);
int blk_write(blk_dev_t *blk, int lba, const int *src);

#endif