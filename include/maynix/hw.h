#ifndef MAYNIX_HW_H
#define MAYNIX_HW_H

/* ============================================================================
 * MAYNIX Hardware Abstraction — MAYN SoC MMIO & Tile Map
 * ============================================================================ */

#define MMIO_CORE_ID      0x000C
#define MMIO_CORE_COUNT   0x000D
#define MMIO_PORTAL_IDX   0x000E
#define MMIO_PORTAL_CFG   0x000F
#define PORTAL_DMA        4
#define PORTAL_DIV        5
#define PORTAL_FPU        6
#define PORTAL_BASE       0x0E00
#define PORTAL_WORDS      32
#define PORTAL_COUNT      8
#define MMIO_OUT          0x0010
#define MMIO_IN           0x0011
#define MMIO_TIMER_CYCLES 0x0020
#define MMIO_INT_VEC      0x0038
#define MMIO_INT_ENABLE   0x0039
#define MMIO_INT_PEND     0x003A
#define MMIO_INT_PERIOD   0x003B
#define MMIO_INT_TRIG     0x003C
#define MMIO_INT_SAVED_IP 0x003D
#define MMIO_INT_RETI     0x003E
#define MMIO_FAULT_VEC    0x003F /* write: fault handler addr; read: faulting addr */

/* Fixed Tile IDs */
#define TILE_SHRAM        0x100
#define TILE_MBOX0        0x200
#define TILE_SYSCTRL      0x380
#define TILE_CORE_CTRL0   TILE_SYSCTRL
#define TILE_BLK          0x400
#define TILE_DMA          0x500
#define TILE_DIV          0x600
#define TILE_FPU          0x700
#define TILE_FB           0x800
#define TILE_PS2          0x900
#define TILE_ETH          0xC00
#define TILE_BITOP        0xD00
#define TILE_RNG      0xD40
#define TILE_FIELDMUL  0xD50
#define PORTAL_BITOP      7
#define PORTAL_FIELDMUL   2

/* DMA tile registers, in words. */
#define DMA_SRC       0
#define DMA_DST       1
#define DMA_LEN       2
#define DMA_CMD       3
#define DMA_BUSY      4
#define DMA_SRC_TILE  6
#define DMA_DST_TILE  7
#define DMA_COPY      1
#define DMA_FILL      2

/* BITOP/Crypto tile register offsets (0xD00..0xD07) */
#define BITOP_A           0x00
#define BITOP_B           0x01
#define BITOP_C           0x02
#define BITOP_CAPS        0x03
#define BITOP_ROTL32      0x04
#define BITOP_ROTR32      0x05
#define BITOP_ROTL        0x06
#define BITOP_ROTR        0x07
#define BITOP_BSWAP32     0x08
#define BITOP_BSWAP       0x09
#define BITOP_BITREV      0x0A
#define BITOP_CLZ         0x0B
#define BITOP_CTZ         0x0C
#define BITOP_POPCNT      0x0D
#define BITOP_MULHU       0x0E
#define BITOP_MULH        0x0F
#define BITOP_CLMUL       0x10
#define BITOP_CLMULH      0x11
#define BITOP_SHA256_SIG0 0x12
#define BITOP_SHA256_SIG1 0x13
#define BITOP_SHA256_SUM0 0x14
#define BITOP_SHA256_SUM1 0x15
#define BITOP_SHA256_CH   0x16
#define BITOP_SHA256_MAJ  0x17
#define BITOP_ANDN        0x18
#define BITOP_CT_SEL      0x19
#define BITOP_ADC_SUM     0x1A
#define BITOP_ADC_CARRY   0x1B
#define BITOP_AES_SBOX    0x1C
#define BITOP_AES_MIXCOL  0x1D

/* Field word multiplier tile registers. */
#define FIELDMUL_CMD      0x00
#define FIELDMUL_DATA     0x01
#define FIELDMUL_DATA_OUT 0x02
#define FIELDMUL_STATUS   0x03

/* Shared System Control and per-core register blocks */
#define SYS_MAGIC          0x0000
#define SYS_VERSION        0x0001
#define SYS_CORE_COUNT     0x0002
#define SYS_RESOURCE_COUNT 0x0003
#define SYS_WINDOW_COUNT   0x0004
#define SYS_WINDOW_SIZE    0x0005
#define SYS_SHRAM_WORDS    0x0006
#define SYS_PORTAL_COUNT   0x0007
#define SYS_PORTAL_WORDS   0x0008
#define SYS_CORE_BASE      0x0100
#define SYS_CORE_STRIDE    0x0020
#define SYS_RESOURCE_BASE  0x1000
#define SYS_RESOURCE_STRIDE 8
#define CCTRL_RST         0
#define CCTRL_HALTED      1
#define CCTRL_IPI         2
#define CCTRL_INT_PEND    3
#define CCTRL_INT_VEC     4
#define CCTRL_INT_EN      5
#define CCTRL_LOAD_ADDR   6
#define CCTRL_LOAD_DATA   7
#define CCTRL_IMPL_ID     9
#define CCTRL_CAPS        10
#define CCTRL_LRAM_WORDS  11

/* Architecture-Scaled Muxer Window Size:
 *   MAYN64: 48-bit word offsets, 8-bit region selector.
 *   MAYN32: 20-bit word offsets, 4-bit region selector.
 */
#ifdef __MAYN64__
#define WIN_SIZE          0x1000000000000
#else
#define WIN_SIZE          0x100000
#endif

/* Kernel Window Convention:
 *   Window 0 (1 * WIN_SIZE): Shared SRAM (Tile 0x100)
 *   Window 1 (2 * WIN_SIZE): Mailbox 0   (Tile 0x200)
 *   Window 2 (3 * WIN_SIZE): Dynamic scratch (DMA / DIV / FPU / System Control / MBOX1)
 *   Window 3 (4 * WIN_SIZE): Block Device (Tile 0x400)
 */
#define SHRAM_WIN         0
#define SHRAM_BASE        (1 * WIN_SIZE)
#define MBOX0_WIN         1
#define MBOX0_BASE        (2 * WIN_SIZE)
#define SCRATCH_WIN       2
#define SCRATCH_BASE      (3 * WIN_SIZE)
#define BLK_WIN           3
#define BLK_BASE          (4 * WIN_SIZE)
#define SHRAM_LOCK        (SHRAM_BASE + 0xFFFF)

static int sys_core_reg(int cid, int reg) {
    return SCRATCH_BASE + SYS_CORE_BASE + cid * SYS_CORE_STRIDE + reg;
}

/* Fixed Kernel Syscall ABI Table in Shared SRAM (accessible to MEXE user programs) */
#define MAYNIX_ABI_MAGIC      0x4D584142 /* "MXAB" */
#define MAYNIX_ABI_BASE       (SHRAM_BASE + 0x0010)
#define MAYNIX_ABI_MAGIC_ADDR (MAYNIX_ABI_BASE + 0)
#define MAYNIX_ABI_SYS_ADDR   (MAYNIX_ABI_BASE + 1)
#define MAYNIX_ABI_ARCH_ADDR  (MAYNIX_ABI_BASE + 2)

/* Detect 64-bit vs 32-bit MAYN architecture at runtime */
static int hw_is_64bit(void) {
    int x = 1;
    int s = 16;
    x = x << s;
    x = x << s;
    return x != 0;
}

#ifdef __MCC__
#define peek(a)          (*(int *)(a))
#define poke(a, v)       (*(int *)(a) = (v))
#define putc(c)          (*(int *)0x0030 = (c))
#define getc()           (*(int *)0x0031)
#define cycles()         (*(int *)0x0020)
#define halt()           asm("    0 ~> IP")
#define mux_map(w, t, o) do { *(int *)0x0008 = (w); *(int *)0x0009 = (t); *(int *)0x000A = (o); *(int *)0x000B = 1; } while (0)
#define fn_addr(f)       ((int)(f))
#define call_addr(a)     (((int (*)(void))(a))())
#endif

static int hw_core_id(void)    { return peek(MMIO_CORE_ID); }
static int hw_core_count(void) { return peek(MMIO_CORE_COUNT); }
static int hw_cycles(void)     { return peek(MMIO_TIMER_CYCLES); }

static void portal_unmap(int p) {
    poke(MMIO_PORTAL_IDX, p & 7);
    poke(MMIO_PORTAL_CFG, 0);
}
static int portal_addr(int p, int x) { return PORTAL_BASE + p * PORTAL_WORDS + x; }
static int portal_cfg_get(int p) {
    poke(MMIO_PORTAL_IDX, p);
    return peek(MMIO_PORTAL_CFG);
}
static void portal_cfg_set(int p, int cfg) {
    poke(MMIO_PORTAL_IDX, p);
    poke(MMIO_PORTAL_CFG, cfg);
}
static void portal_map(int p, int tile, int base) {
    portal_cfg_set(p, (int)0x80000000 | ((tile & 0xFFF) << 16) | (base & 0xFFFF));
}

#endif
