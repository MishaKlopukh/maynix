/* ============================================================================
 * MAYNIX Stage-2 Bootloader (boot/stage2.c)
 *   Linked at high LRAM (0xC000, stack 0xFC00) so it can load the full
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
static int s2_probe_tiles(void) {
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

    /* Bit 2: DMA (0x500) */
    mux_map(SCRATCH_WIN, TILE_DMA, 0);
    poke(SCRATCH_BASE + 0, 0x100);
    if (peek(SCRATCH_BASE + 0) == 0x100) mask |= 4;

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

    /* Bit 5: FB (0x800), Bit 6: PS2 (0x900), Bit 7: CoreCtrl (0x380) */
    mask |= 32 | 64 | 128;
    return mask;
}

int main(void) {
    int t0 = hw_cycles();
    int is64 = hw_is_64bit();
    int ncores = hw_core_count();
    int tmask = s2_probe_tiles();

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
    int cc_lba     = peek(BLK_BUF + 10);
    int cc_secs    = peek(BLK_BUF + 11);
    int as_lba     = peek(BLK_BUF + 12);
    int as_secs    = peek(BLK_BUF + 13);
    int ld_lba     = peek(BLK_BUF + 14);
    int ld_secs    = peek(BLK_BUF + 15);
    int wrk_lba    = peek(BLK_BUF + 16);
    int wrk_secs   = peek(BLK_BUF + 17);

    /* Load kernel sectors into LRAM 0x0000.. (skipping MMIO 0x0000..0x003F) */
    int sec;
    int dst = 0;
    for (sec = 0; sec < kern_secs; sec++) {
        poke(BLK_LBA, kern_lba + sec);
        poke(BLK_CMD, 1);
        int w;
        for (w = 0; w < 256; w++) {
            int val = peek(BLK_BUF + w);
            if (dst >= 0x40 && dst < 0xEF00) {
                poke(dst, val);
            }
            dst++;
        }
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
    poke(SHRAM_BASE + 8, cc_lba);
    poke(SHRAM_BASE + 9, cc_secs);
    poke(SHRAM_BASE + 10, as_lba);
    poke(SHRAM_BASE + 11, as_secs);
    poke(SHRAM_BASE + 12, ld_lba);
    poke(SHRAM_BASE + 13, ld_secs);
    poke(SHRAM_BASE + 14, wrk_lba);
    poke(SHRAM_BASE + 15, wrk_secs);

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
