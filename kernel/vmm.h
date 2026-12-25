#ifndef MAYNIX_VMM_H
#define MAYNIX_VMM_H

#include "../include/maynix/hw.h"

/* ============================================================================
 * MAYNIX Banked Memory & Muxer Window Manager (kernel/vmm.h)
 *   Essential for MAYN32 (64K-word LRAM per core) and scalable to multi-MB
 *   external SDRAM on FPGA.
 *
 *   Hardware Windows (0..7 -> 0x10000..0x80000):
 *     Win 0 (0x10000): SHRAM Bank 0 (BootInfo, Syscall ABI, SMP/Res tables)
 *     Win 1 (0x20000): Mailbox 0 (Tile 0x200)
 *     Win 2 (0x30000): Dynamic Driver Scratch (DMA, DIV, FPU, CoreCtrl)
 *     Win 3 (0x40000): Block Disk (Tile 0x400)
 *     Win 4 (0x50000): MFS Bank Window (maps SHRAM Banks 2..7 on demand)
 *     Win 5 (0x60000): User/Process Bank Window A (dynamically provisioned)
 *     Win 6 (0x70000): User/Process Bank Window B (dynamically provisioned)
 *     Win 7 (0x80000): Display FB (Tile 0x800) / PS2 Input (Tile 0x900)
 *
 *   Memory Banks (16 x 4096-word banks in SHRAM):
 *     Bank 0:     Kernel ABI + BootInfo + SMP + DMA scratch (reserved)
 *     Bank 1:     Kernel compiler/pipe extended arena (reserved)
 *     Banks 2..7: MFS storage pool (48 slots x 512 words = 24,576 words)
 *     Banks 8..15: 8 Dynamically provisionable user/process banks (32K words)
 * ============================================================================ */

#define VMM_NUM_WINS    8
#define VMM_NUM_BANKS   16
#define VMM_BANK_WORDS  4096
#define VMM_USER_FIRST  8

#define MFS_WIN         4
#define MFS_WIN_BASE    0x50000
#define USER_WIN_A      5
#define USER_WIN_A_BASE 0x60000
#define USER_WIN_B      6
#define USER_WIN_B_BASE 0x70000
#define GFX_WIN         7
#define GFX_WIN_BASE    0x80000

/* Window & bank tracking tables */
int g_win_tile[VMM_NUM_WINS];
int g_win_off[VMM_NUM_WINS];
int g_win_pinned[VMM_NUM_WINS];

/* Bank owner: -2=kernel, -1=MFS, 0=FREE, >0=owner_pid */
int g_bank_owner[VMM_NUM_BANKS];

static void vmm_map_win(int win, int tile, int offset) {
    if (win < 0 || win >= VMM_NUM_WINS) return;
    mux_map(win, tile, offset);
    g_win_tile[win] = tile;
    g_win_off[win]  = offset;
}

static void vmm_init(void) {
    int i;
    for (i = 0; i < VMM_NUM_WINS; i++) {
        g_win_tile[i] = 0;
        g_win_off[i] = 0;
        g_win_pinned[i] = 0;
    }
    vmm_map_win(SHRAM_WIN,   TILE_SHRAM, 0);      g_win_pinned[SHRAM_WIN] = 1;
    vmm_map_win(MBOX0_WIN,   TILE_MBOX0, 0);      g_win_pinned[MBOX0_WIN] = 1;
    vmm_map_win(SCRATCH_WIN, TILE_DMA,   0);      g_win_pinned[SCRATCH_WIN] = 0;
    vmm_map_win(BLK_WIN,     TILE_BLK,   0);      g_win_pinned[BLK_WIN] = 1;
    vmm_map_win(MFS_WIN,     TILE_SHRAM, 0x2000); g_win_pinned[MFS_WIN] = 1;
    vmm_map_win(USER_WIN_A,  TILE_SHRAM, 0x8000); g_win_pinned[USER_WIN_A] = 0;
    vmm_map_win(USER_WIN_B,  TILE_SHRAM, 0x9000); g_win_pinned[USER_WIN_B] = 0;
    vmm_map_win(GFX_WIN,     TILE_FB,    0);      g_win_pinned[GFX_WIN] = 0;

    g_bank_owner[0] = -2;
    g_bank_owner[1] = -2;
    for (i = 2; i < VMM_USER_FIRST; i++) g_bank_owner[i] = -1;
    for (i = VMM_USER_FIRST; i < VMM_NUM_BANKS; i++) g_bank_owner[i] = 0;
}

static int vmm_bank_alloc(int owner_pid) {
    int i;
    if (owner_pid <= 0) owner_pid = 1;
    for (i = VMM_USER_FIRST; i < VMM_NUM_BANKS; i++) {
        if (g_bank_owner[i] == 0) {
            g_bank_owner[i] = owner_pid;
            return i;
        }
    }
    return -1;
}

static int vmm_bank_free(int bank_id) {
    if (bank_id < VMM_USER_FIRST || bank_id >= VMM_NUM_BANKS) return -1;
    g_bank_owner[bank_id] = 0;
    return 0;
}

/* Map a memory bank (0..15) into User Window A (slot=0 -> 0x60000) or B (slot=1 -> 0x70000).
 * Returns the mapped base address, or 0 on error. */
static int vmm_map_user_bank(int slot, int bank_id) {
    if (bank_id < 0 || bank_id >= VMM_NUM_BANKS) return 0;
    int win = (slot == 0) ? USER_WIN_A : USER_WIN_B;
    vmm_map_win(win, TILE_SHRAM, bank_id * VMM_BANK_WORDS);
    return (slot == 0) ? USER_WIN_A_BASE : USER_WIN_B_BASE;
}

#endif
