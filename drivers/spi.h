#ifndef MAYNIX_SPI_H
#define MAYNIX_SPI_H

#define SPI_OFF_STATUS 0x00
#define SPI_OFF_CTRL   0x01  /* bits[2:1]={CPOL,CPHA}, bits[6:3]=cs_n (active-low) */
#define SPI_OFF_DIV    0x02
#define SPI_OFF_TXRX   0x03
#define SPI_OFF_BURST  0x04  /* 1=TX 512B from sec_buf, 2=RX 512B into sec_buf */
#define SPI_OFF_BUF    0x0100

typedef struct {
    int win;
    int tile;
    int base;
    int div;
} spi_bus_t;

typedef struct {
    spi_bus_t *bus;
    int cs_bit;   /* e.g. 0 for CS0_N (bit 0 of CTRL), 1 for CS1_N, etc. */
    int mode;     /* CPOL/CPHA bits shifted to match CTRL */
} spi_dev_t;

void spi_bus_init(spi_bus_t *bus, int win, int tile, int base, int div);
void spi_dev_init(spi_dev_t *dev, spi_bus_t *bus, int cs_bit, int mode);
void spi_cs(const spi_dev_t *dev, int asserted);
int  spi_xfer(const spi_dev_t *dev, int tx);

#endif