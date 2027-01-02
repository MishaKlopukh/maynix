#include "blk.h"
#include "../include/maynix/hw.h"

static int spi_wait_r1(const spi_dev_t *spi) {
    int tries;
    for (tries = 0; tries < 64; tries++) {
        int r = spi_xfer(spi, 0xFF);
        if (r != 0xFF) return r;
    }
    return 0xFF;
}

static void sd_send_cmd(const spi_dev_t *spi, int cmd, int arg, int crc) {
    spi_xfer(spi, 0x40 | (cmd & 0x3F));
    spi_xfer(spi, (arg >> 24) & 0xFF);
    spi_xfer(spi, (arg >> 16) & 0xFF);
    spi_xfer(spi, (arg >> 8) & 0xFF);
    spi_xfer(spi, arg & 0xFF);
    spi_xfer(spi, crc & 0xFF);
}

int blk_dev_init(blk_dev_t *blk, spi_dev_t *spi) {
    int i;
    blk->spi  = spi;
    blk->is64 = hw_is_64bit();

    spi_cs(spi, 0);
    for (i = 0; i < 10; i++) spi_xfer(spi, 0xFF); /* 80 dummy clocks */

    spi_cs(spi, 1);
    sd_send_cmd(spi, 0, 0, 0x95); /* CMD0 */
    if (spi_wait_r1(spi) != 0x01) {
        spi_cs(spi, 0);
        return -1;
    }

    for (i = 0; i < 64; i++) {
        sd_send_cmd(spi, 55, 0, 0x65); /* CMD55 */
        spi_wait_r1(spi);
        sd_send_cmd(spi, 41, 0x40000000, 0x77); /* ACMD41 (HCS=1) */
        if (spi_wait_r1(spi) == 0x00) {
            spi_cs(spi, 0);
            return 0;
        }
    }
    spi_cs(spi, 0);
    return -1;
}

static int sd_read_sec512(const blk_dev_t *blk, int sd_lba, int *dst) {
    const spi_dev_t *spi = blk->spi;
    int i, b;
    int words = blk->is64 ? 64 : 128;
    int bytes_per_word = blk->is64 ? 8 : 4;

    spi_cs(spi, 1);
    sd_send_cmd(spi, 17, sd_lba, 0x01); /* CMD17 */
    if (spi_wait_r1(spi) != 0x00) {
        spi_cs(spi, 0);
        return -1;
    }
    while (spi_xfer(spi, 0xFF) != 0xFE) { /* wait for data token */ }

    for (i = 0; i < words; i++) {
        int w = 0;
        for (b = 0; b < bytes_per_word; b++) {
            w = (w << 8) | spi_xfer(spi, 0xFF);
        }
        dst[i] = w;
    }
    spi_xfer(spi, 0xFF);
    spi_xfer(spi, 0xFF);
    spi_cs(spi, 0);
    return 0;
}

static int sd_write_sec512(const blk_dev_t *blk, int sd_lba, const int *src) {
    const spi_dev_t *spi = blk->spi;
    int i, b;
    int words = blk->is64 ? 64 : 128;
    int bytes_per_word = blk->is64 ? 8 : 4;

    spi_cs(spi, 1);
    sd_send_cmd(spi, 24, sd_lba, 0x01); /* CMD24 */
    if (spi_wait_r1(spi) != 0x00) {
        spi_cs(spi, 0);
        return -1;
    }

    spi_xfer(spi, 0xFE);
    for (i = 0; i < words; i++) {
        int w = src[i];
        for (b = bytes_per_word - 1; b >= 0; b--) {
            spi_xfer(spi, (w >> (b * 8)) & 0xFF);
        }
    }
    spi_xfer(spi, 0xFF);
    spi_xfer(spi, 0xFF);

    int resp = spi_wait_r1(spi) & 0x1F;
    while (spi_xfer(spi, 0xFF) == 0x00) { /* wait while card busy */ }
    spi_cs(spi, 0);

    return (resp == 0x05) ? 0 : -1;
}

int blk_read(blk_dev_t *blk, int lba, int *dst) {
    int nsecs = blk->is64 ? 4 : 2;
    int wper  = blk->is64 ? 64 : 128;
    int base  = lba * nsecs;
    int s;

    for (s = 0; s < nsecs; s++) {
        if (sd_read_sec512(blk, base + s, dst + s * wper) != 0)
            return -1;
    }
    return 0;
}

int blk_write(blk_dev_t *blk, int lba, const int *src) {
    int nsecs = blk->is64 ? 4 : 2;
    int wper  = blk->is64 ? 64 : 128;
    int base  = lba * nsecs;
    int s;

    for (s = 0; s < nsecs; s++) {
        if (sd_write_sec512(blk, base + s, src + s * wper) != 0)
            return -1;
    }
    return 0;
}