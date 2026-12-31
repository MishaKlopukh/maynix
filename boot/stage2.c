/* ============================================================================
 * MAYNIX Stage-2 Bootloader (boot/stage2.c)
 *   Linked at high LRAM (0xF800, stack 0xFFE0) so it can load the full
 *   MAYNIX Kernel into low LRAM (0x0040..0xBFFF) without self-overwrite!
 *
 *   Responsibilities:
 *     1. Probe hardware architecture (MAYN64 vs MAYN32), SMP core count,
 *        and available SoC accelerator tiles (SHRAM, BLK, DMA, DIV, FPU, FB, PS2).
 *     2. Populate boot_info_t in SHRAM[0x0000..0x000F] (magic "MXBI").
 *     3. Read Sector 0 (MXBT) to locate the MAYNIX kernel on Block Disk.
 *     4. Load kernel sectors into LRAM 0x0040.. (skipping MMIO 0x0000..0x003F).
 *     5. Jump to kernel_entry!
 * ============================================================================ */

#include "../include/maynix/hw.h"
#include "../include/maynix/hwinfo.h"

#define BLK_LBA    (BLK_BASE + 0)
#define BLK_CMD    (BLK_BASE + 1)
#define BLK_STATUS (BLK_BASE + 2)
#define BLK_BUF    (BLK_BASE + 0x100)

#define MXBT_MAGIC 0x4D584254 /* "MXBT" */
#define MXBI_MAGIC 0x4D584249 /* "MXBI" */

static void s2_puts(const char *s) {
    int i = 0;
    while (s[i]) { putc(s[i]); i++; }
}

static void s2_putint(int n) {
    if (n == 0) { putc('0'); return; }
    if (n < 0) { putc('-'); n = -n; }
    char buf[20];
    int i = 0;
    while (n > 0) { buf[i++] = '0' + (n % 10); n = n / 10; }
    while (i > 0) putc(buf[--i]);
}

/* Probe which hardware tiles respond on the SoC */
static int s2_probe_tiles(int *dma_tile) {
    int mask = 0;
    /* Bit 0: SHRAM (0x100) */
    mux_map(SHRAM_WIN, TILE_SHRAM, 0);
    poke(SHRAM_BASE + 0x000F, 0x5A5A);
    if (peek(SHRAM_BASE + 0x000F) == 0x5A5A) mask |= 1;

    /* Bit 1: BLK (0x400) */
    mux_map(BLK_WIN, TILE_BLK, 0);
    poke(BLK_LBA, 0);
    poke(BLK_CMD, 1);
    if (peek(BLK_STATUS) == 0 && peek(BLK_BUF + 0) == MXBT_MAGIC) mask |= 2;

    /* Only issue a local RAM transfer when the fabric advertises the
     * route. A controller on a shared-RAM-only fabric cannot reach tile 0. */
    *dma_tile = 0;
    mux_map(SCRATCH_WIN, TILE_SYSCTRL, 0);
    if (peek(SCRATCH_BASE + SYS_MAGIC) == MSYS_MAGIC) {
        int n = peek(SCRATCH_BASE + SYS_RESOURCE_COUNT);
        int i;
        for (i = 0; i < n; i++) {
            int d = SCRATCH_BASE + SYS_RESOURCE_BASE + i * SYS_RESOURCE_STRIDE;
            if (peek(d) != MAYN_RES_DMA) continue;
            mask |= 4;
            int caps = peek(d + 3);
            if ((caps & (DMA_CAP_COPY | DMA_CAP_LRAM)) == (DMA_CAP_COPY | DMA_CAP_LRAM)) {
                *dma_tile = peek(d + 2);
                break;
            }
        }
    }

    /* Bit 3: DIV (0x600) */
    mux_map(SCRATCH_WIN, TILE_DIV, 0);
    poke(SCRATCH_BASE + 0, 42);
    poke(SCRATCH_BASE + 1, 6);
    if (peek(SCRATCH_BASE + 6) == 7) mask |= 8;

    /* Bit 4: FPU (0x700) */
    mux_map(SCRATCH_WIN, TILE_FPU, 0);
    poke(SCRATCH_BASE + 0, 10);
    int f10 = peek(SCRATCH_BASE + 8);
    poke(SCRATCH_BASE + 0, f10);
    if (peek(SCRATCH_BASE + 9) == 10) mask |= 16;

    /* Bit 5: FB (0x800), Bit 6: PS2 (0x900), Bit 7: System Control (0x380) */
    mask |= 32 | 64 | 128;
    return mask;
}

int main(void) {
    int t0 = hw_cycles();
    int is64 = hw_is_64bit();
    int ncores = hw_core_count();
    int dma_tile;
    int tmask = s2_probe_tiles(&dma_tile);

    /* Read Sector 0 (MXBT Boot Superblock) */
    mux_map(BLK_WIN, TILE_BLK, 0);
    poke(BLK_LBA, 0);
    poke(BLK_CMD, 1);
    if (peek(BLK_BUF + 0) != MXBT_MAGIC) {
        s2_puts("[S2] ERR: bad MXBT\n");
        halt();
    }

    int kern_lba   = peek(BLK_BUF + 6);
    int kern_secs  = peek(BLK_BUF + 7);
    int kern_entry = peek(BLK_BUF + 8);
    int mfs_lba    = peek(BLK_BUF + 9);

    /* Skip MMIO, the compact portal page and the running loader. The
     * block device has one buffer, so complete each copy before refilling. */
    if (dma_tile) {
        mux_map(SCRATCH_WIN, dma_tile, 0);
        if (peek(SCRATCH_BASE + DMA_BUSY)) dma_tile = 0;
    }
    if (dma_tile) {
        poke(SCRATCH_BASE + DMA_SRC_TILE, TILE_BLK);
        poke(SCRATCH_BASE + DMA_DST_TILE, 0);
    }
    int sec;
    for (sec = 0; sec < kern_secs && sec < 0xF8; sec++) {
        if (sec == 0x0E) continue;
        poke(BLK_LBA, kern_lba + sec);
        poke(BLK_CMD, 1);
        int start = sec == 0 ? 0x40 : 0;
        int dst = sec << 8;
        if (dma_tile) {
            poke(SCRATCH_BASE + DMA_SRC, 0x100 + start);
            poke(SCRATCH_BASE + DMA_DST, dst + start);
            poke(SCRATCH_BASE + DMA_LEN, 256 - start);
            poke(SCRATCH_BASE + DMA_CMD, DMA_COPY);
            while (peek(SCRATCH_BASE + DMA_BUSY)) {}
        } else {
            int w;
            for (w = start; w < 256; w++) poke(dst + w, peek(BLK_BUF + w));
        }
    }
    if (dma_tile) {
        poke(SCRATCH_BASE + DMA_SRC_TILE, TILE_SHRAM);
        poke(SCRATCH_BASE + DMA_DST_TILE, TILE_SHRAM);
    }

    /* Populate boot_info_t in SHRAM[0x0000..0x000F] */
    mux_map(SHRAM_WIN, TILE_SHRAM, 0);
    poke(SHRAM_BASE + 0, MXBI_MAGIC);
    poke(SHRAM_BASE + 1, is64 ? 64 : 32);
    poke(SHRAM_BASE + 2, ncores);
    poke(SHRAM_BASE + 3, tmask);
    poke(SHRAM_BASE + 4, mfs_lba);
    poke(SHRAM_BASE + 5, kern_secs * 256);
    poke(SHRAM_BASE + 6, 2); /* boot_stage = 2 */
    poke(SHRAM_BASE + 7, hw_cycles() - t0);

    s2_puts("[S2] MAYNIX Stage-2: ");
    s2_puts(is64 ? "MAYN64" : "MAYN32");
    s2_puts(" smp="); s2_putint(ncores);
    s2_puts(" tiles="); s2_putint(tmask);
    s2_puts(" kernel="); s2_putint(kern_secs * 256);
    s2_puts("w -> boot!\n");

    /* Jump to kernel entry point */
    call_addr(kern_entry);
    halt();
    return 0;
}
