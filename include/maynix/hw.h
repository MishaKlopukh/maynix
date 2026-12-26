#ifndef MAYNIX_HW_H
#define MAYNIX_HW_H

/* ============================================================================
 * MAYNIX Hardware Abstraction — MAYN SoC MMIO & Tile Map
 * ============================================================================ */

#define MMIO_CORE_ID      0x000C
#define MMIO_CORE_COUNT   0x000D
#define MMIO_OUT          0x0010
#define MMIO_IN           0x0011
#define MMIO_TIMER_CYCLES 0x0020
#define MMIO_INT_VEC      0x0038
#define MMIO_INT_ENABLE   0x0039
#define MMIO_INT_PEND     0x003A
#define MMIO_INT_PERIOD   0x003B
#define MMIO_INT_SAVED_IP 0x003D
#define MMIO_INT_RETI     0x003E
#define MMIO_FAULT_VEC    0x003F /* write: fault handler addr; read: faulting addr */

/* Fixed Tile IDs */
#define TILE_SHRAM        0x100
#define TILE_MBOX0        0x200
#define TILE_CORE_CTRL0   0x380
#define TILE_BLK          0x400
#define TILE_DMA          0x500
#define TILE_DIV          0x600
#define TILE_FPU          0x700
#define TILE_FB           0x800
#define TILE_PS2          0x900

/* Core Control Registers (Tile 0x380 + k) */
#define CCTRL_RST         0
#define CCTRL_HALTED      1
#define CCTRL_IPI         2
#define CCTRL_INT_VEC     3
#define CCTRL_INT_EN      4
#define CCTRL_LOAD_ADDR   6
#define CCTRL_LOAD_DATA   7
#define SHRAM_LOCK        0x1FFFF

/* Kernel Window Convention:
 *   Window 0 (0x10000): Shared SRAM (Tile 0x100)
 *   Window 1 (0x20000): Mailbox 0   (Tile 0x200)
 *   Window 2 (0x30000): Dynamic scratch (DMA / DIV / FPU / CoreCtrl / MBOX1)
 *   Window 3 (0x40000): Block Device (Tile 0x400)
 */
#define SHRAM_WIN         0
#define SHRAM_BASE        0x10000
#define MBOX0_WIN         1
#define MBOX0_BASE        0x20000
#define SCRATCH_WIN       2
#define SCRATCH_BASE      0x30000
#define BLK_WIN           3
#define BLK_BASE          0x40000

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

static int hw_core_id(void)    { return peek(MMIO_CORE_ID); }
static int hw_core_count(void) { return peek(MMIO_CORE_COUNT); }
static int hw_cycles(void)     { return peek(MMIO_TIMER_CYCLES); }

#endif
