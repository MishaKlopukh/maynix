#include "spi.h"
#include "../include/maynix/hw.h"
#include "../kernel/vmm.h"

void spi_bus_init(spi_bus_t *bus, int win, int tile, int base, int div) {
    bus->win  = win;
    bus->tile = tile;
    bus->base = base;
    bus->div  = div;

    vmm_map_win(bus->win, bus->tile, 0);
    poke(bus->base + SPI_OFF_DIV, div);
    poke(bus->base + SPI_OFF_CTRL, 0xFF); /* all active-low CS_N deasserted */
}

void spi_dev_init(spi_dev_t *dev, spi_bus_t *bus, int cs_bit, int mode) {
    dev->bus    = bus;
    dev->cs_bit = cs_bit;
    dev->mode   = mode;
}

static void spi_select_bus(const spi_bus_t *bus) {
    vmm_map_win(bus->win, bus->tile, 0);
}

void spi_cs(const spi_dev_t *dev, int asserted) {
    spi_bus_t *bus = dev->bus;
    spi_select_bus(bus);

    int mask = 1 << (dev->cs_bit + 3); /* CS0_N is bit 3 of CTRL */
    int ctrl = peek(bus->base + SPI_OFF_CTRL);
    if (asserted) ctrl &= ~mask; /* active-low */
    else          ctrl |=  mask;

    /* preserve mode bits CPOL/CPHA in bits[2:1] */
    poke(bus->base + SPI_OFF_CTRL, (ctrl & ~0x06) | (dev->mode & 0x06));
}

int spi_xfer(const spi_dev_t *dev, int tx) {
    spi_bus_t *bus = dev->bus;
    poke(bus->base + SPI_OFF_TXRX, tx & 0xFF);
    while (peek(bus->base + SPI_OFF_STATUS) & 1) { /* wait while BUSY */ }
    return peek(bus->base + SPI_OFF_TXRX) & 0xFF;
}