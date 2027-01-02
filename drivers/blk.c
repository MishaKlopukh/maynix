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

#ifdef __MAYN_32__
#define inline64 inline
#else
#define inline64
#endif

static inline64 int spi_xfer_fast(int base, int tx) {
    poke(base + SPI_OFF_TXRX, tx & 0xFF);
    while (peek(base + SPI_OFF_STATUS) & 1) {}
    return peek(base + SPI_OFF_TXRX) & 0xFF;
}

static void spi_burst(int base, int mode) {
    poke(base + SPI_OFF_BURST, mode);
    while (peek(base + SPI_OFF_STATUS) & 1) {}
}

int blk_read(const blk_dev_t *blk, int lba, int *dst) {
    const spi_dev_t *spi = blk->spi;
    int base = spi->bus->base;
    int nsecs = blk->is64 ? 4 : 2;
    int words = blk->is64 ? 64 : 128;
    int bpw   = blk->is64 ? 8 : 4;
    int s, i, b;

    spi_cs(spi, 1);
    sd_send_cmd(spi, 18, lba * nsecs, 0x01); /* CMD18 */
    if (spi_wait_r1(spi) != 0x00) {
        spi_cs(spi, 0);
        return -1;
    }

    for (s = 0; s < nsecs; s++) {
        while (spi_xfer_fast(base, 0xFF) != 0xFE) {}
        spi_burst(base, 2); /* RX 512B -> sec_buf */
        for (i = 0; i < words; i++) {
            dst[s * words + i] = peek(base + SPI_OFF_BUF + i);
        }
        spi_xfer_fast(base, 0xFF); /* CRC */
        spi_xfer_fast(base, 0xFF);
    }

    sd_send_cmd(spi, 12, 0, 0x01); /* CMD12 stop transmission */
    spi_xfer_fast(base, 0xFF);     /* stuff byte */
    spi_wait_r1(spi);
    while (spi_xfer_fast(base, 0xFF) == 0x00) {}
    spi_cs(spi, 0);
    return 0;
}

int blk_write(const blk_dev_t *blk, int lba, const int *src) {
    const spi_dev_t *spi = blk->spi;
    int base = spi->bus->base;
    int nsecs = blk->is64 ? 4 : 2;
    int words = blk->is64 ? 64 : 128;
    int bpw   = blk->is64 ? 8 : 4;
    int s, i, b;

    spi_cs(spi, 1);
    sd_send_cmd(spi, 25, lba * nsecs, 0x01); /* CMD25 */
    if (spi_wait_r1(spi) != 0x00) {
        spi_cs(spi, 0);
        return -1;
    }

    for (s = 0; s < nsecs; s++) {
        spi_xfer_fast(base, 0xFC); /* multi-block start token */
        for (i = 0; i < words; i++) {
            poke(base + SPI_OFF_BUF + i, src[s * words + i]);
        }
        spi_burst(base, 1); /* TX 512B from sec_buf */
        spi_xfer_fast(base, 0xFF); /* dummy CRC */
        spi_xfer_fast(base, 0xFF);
        if ((spi_wait_r1(spi) & 0x1F) != 0x05) {
            spi_cs(spi, 0);
            return -1;
        }
        while (spi_xfer_fast(base, 0xFF) == 0x00) {}
    }

    spi_xfer_fast(base, 0xFD); /* stop-tran token */
    spi_xfer_fast(base, 0xFF);
    while (spi_xfer_fast(base, 0xFF) == 0x00) {}
    spi_cs(spi, 0);
    return 0;
}