/* ============================================================================
 * MAYNIX Stage-2 Bootloader (boot/stage2.c)
 *   Linked at high LRAM (0xFA00, stack 0xFFE0) so it can load the full
 *   MAYNIX Kernel into low LRAM (0x0040..0xBFFF) without self-overwrite!
 *
 *   Responsibilities:
 *     1. Probe hardware architecture (MAYN64 vs MAYN32), SMP core count,
 *        and available SoC accelerator tiles (SHRAM, BLK, DMA, DIV, FPU, FB,
 * PS2).
 *     2. Populate boot_info_t in SHRAM[0x0000..0x000F] (magic "MXBI").
 *     3. Read Sector 0 (MXBT) to locate the MAYNIX kernel on Block Disk.
 *     4. Load kernel sectors into LRAM 0x0040.. (skipping MMIO 0x0000..0x003F).
 *     5. Jump to kernel_entry!
 * ============================================================================
 */

#include "../include/maynix/hw.h"

#define SPI_STATUS (BLK_BASE + 0)
#define SPI_CTRL (BLK_BASE + 1)
#define SPI_DIV (BLK_BASE + 2)
#define SPI_TXRX (BLK_BASE + 3)
#define SPI_BURST (BLK_BASE + 4)
#define SPI_BUF (BLK_BASE + 0x100)

#define SPI_ASSERT   0x70 /* CS0_N=0, CS[3:1]=1, mode 0 */
#define SPI_DEASSERT 0x78 /* all CS_N=1, mode 0 */

#define MXBT_MAGIC 0x4D584254 /* "MXBT" */
#define MXBI_MAGIC 0x4D584249 /* "MXBI" */

static int s2_sec_buf[256];

static void s2_puts(const char *s) {
  int i = 0;
  while (s[i]) {
    putc(s[i]);
    i++;
  }
}

static void s2_putint(int n) {
  if (n == 0) {
    putc('0');
    return;
  }
  if (n < 0) {
    putc('-');
    n = -n;
  }
  char buf[20];
  int i = 0;
  while (n > 0) {
    buf[i++] = '0' + (n % 10);
    n = n / 10;
  }
  while (i > 0)
    putc(buf[--i]);
}

static int spi_xfer(int tx) {
  poke(SPI_TXRX, tx & 0xFF);
  while (peek(SPI_STATUS) & 1) { /* wait while BUSY */
  }
  return peek(SPI_TXRX) & 0xFF;
}

static int spi_wait_r1(void) {
  int tries;
  for (tries = 0; tries < 64; tries++) {
    int r = spi_xfer(0xFF);
    if (r != 0xFF)
      return r;
  }
  return 0xFF;
}

static void spi_burst(int mode) {
  poke(SPI_BURST, mode);
  while (peek(SPI_STATUS) & 1) { /* wait while BUSY */
  }
}

static void sd_read_sec512(int sd_lba, int *dst, int is64) {
  int i;
  int words = is64 ? 64 : 128;

  poke(SPI_CTRL, SPI_ASSERT); /* CS0_N = 0 */
  spi_xfer(0x51);             /* CMD17 */
  spi_xfer((sd_lba >> 24) & 0xFF);
  spi_xfer((sd_lba >> 16) & 0xFF);
  spi_xfer((sd_lba >> 8) & 0xFF);
  spi_xfer(sd_lba & 0xFF);
  spi_xfer(0x01);

  spi_wait_r1();
  while (spi_xfer(0xFF) != 0xFE) { /* wait for data token */
  }

  spi_burst(2); /* RX 512B -> sec_buf */
  for (i = 0; i < words; i++) {
    dst[i] = peek(SPI_BUF + i);
  }
  spi_xfer(0xFF); /* CRC */
  spi_xfer(0xFF);
}

static void sd_read_blk(int lba, int *dst, int is64) {
  int nsecs = is64 ? 4 : 2;
  int wper = is64 ? 64 : 128;
  int base = lba * nsecs;
  int s;
  for (s = 0; s < nsecs; s++) {
    sd_read_sec512(base + s, dst + s * wper, is64);
  }
}

int main(void) {
  int t0 = hw_cycles();
  int is64 = hw_is_64bit();
  int ncores = hw_core_count();

  /* Map SPI Master and read MXBT Boot Superblock (LBA 0) */
  mux_map(BLK_WIN, TILE_BLK, 0);
  poke(SPI_DIV, 2);
  sd_read_blk(0, s2_sec_buf, is64);
  if ((s2_sec_buf[0] & 0xFFFFFFFF) != MXBT_MAGIC) {
    s2_putint(s2_sec_buf[0]);
    s2_puts("[S2] ERR: bad MXBT\n");
    halt();
  }

  int kern_lba = s2_sec_buf[6];
  int kern_secs = s2_sec_buf[7];
  int kern_entry = s2_sec_buf[8];
  int mfs_lba = s2_sec_buf[9];

  /* Load kernel sectors into LRAM 0x0000.. (skipping MMIO 0x0000..0x003F) */
  int sec;
  int dst = 0;
  for (sec = 0; sec < kern_secs; sec++) {
    sd_read_blk(kern_lba + sec, s2_sec_buf, is64);
    int w;
    for (w = 0; w < 256; w++) {
      int val = s2_sec_buf[w];
      if (dst >= 0x40 && (dst < 0x0E00 || dst >= 0x0F00) && dst < 0xFA00) {
        poke(dst, val);
      }
      dst++;
    }
  }
  poke(SPI_CTRL, 1); /* CS_N = 1 */

  /* Populate boot_info_t in SHRAM[0x0000..0x000F] */
  mux_map(SHRAM_WIN, TILE_SHRAM, 0);
  poke(SHRAM_BASE + 0, MXBI_MAGIC);
  poke(SHRAM_BASE + 1, is64 ? 64 : 32);
  poke(SHRAM_BASE + 2, ncores);
  poke(SHRAM_BASE + 3, 0); /* reserved */
  poke(SHRAM_BASE + 4, mfs_lba);
  poke(SHRAM_BASE + 5, kern_secs * 256);
  poke(SHRAM_BASE + 6, 2); /* boot_stage = 2 */
  poke(SHRAM_BASE + 7, hw_cycles() - t0);

  s2_puts("[S2] MAYNIX Stage-2: ");
  s2_puts(is64 ? "MAYN64" : "MAYN32");
  s2_puts(" smp=");
  s2_putint(ncores);
  s2_puts(" kernel=");
  s2_putint(kern_secs * 256);
  s2_puts("w -> boot!\n");

  /* Jump to kernel entry point */
  call_addr(kern_entry);
  halt();
  return 0;
}