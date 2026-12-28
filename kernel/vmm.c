#include "vmm.h"
#include "res.h"

int g_win_tile[VMM_NUM_WINS];
int g_win_off[VMM_NUM_WINS];
int g_win_pinned[VMM_NUM_WINS];
int g_bank_owner[VMM_NUM_BANKS];

void vmm_map_win(int win, int tile, int offset) {
    if (win < 0 || win >= VMM_NUM_WINS) return;
    int irq_en = peek(MMIO_INT_ENABLE);
    if (irq_en) poke(MMIO_INT_ENABLE, 0);
    mux_map(win, tile, offset);
    g_win_tile[win] = tile;
    g_win_off[win]  = offset;
    if (irq_en) poke(MMIO_INT_ENABLE, 1);
}

void vmm_init(void) {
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

int vmm_bank_alloc(int owner_pid) {
    int i;
    if (owner_pid <= 0) owner_pid = 1;
    for (i = VMM_USER_FIRST; i < VMM_NUM_BANKS; i++) {
        if (g_hw.shram_words > 0 && vmm_bank_sh_off(i) + VMM_BANK_WORDS > g_hw.shram_words) break;
        if (g_bank_owner[i] == 0) {
            g_bank_owner[i] = owner_pid;
            return i;
        }
    }
    return -1;
}

int vmm_bank_free(int bank_id) {
    if (bank_id < VMM_USER_FIRST || bank_id >= VMM_NUM_BANKS) return -1;
    g_bank_owner[bank_id] = 0;
    return 0;
}

int vmm_bank_sh_off(int bank_id) {
    if (bank_id >= VMM_USER_FIRST && g_hw.shram_words >= 0x1000000) {
        /* 64Kw user banks above 10Mw MEX2 region (0x420000..0xE20000) */
        return 0xE20000 + (bank_id - VMM_USER_FIRST) * 0x10000;
    }
    if (bank_id >= VMM_USER_FIRST && g_hw.shram_words >= 0x800000) {
        /* 64Kw (512 KB) user banks above 128Kw*64 MEX2 region */
        return 0xC20000 + (bank_id - VMM_USER_FIRST) * 0x10000;
    }
    if (bank_id >= VMM_USER_FIRST && g_hw.shram_words >= 0x140000) {
        /* 16Kw user banks in top 256Kw of SHRAM */
        return (g_hw.shram_words - 0x40000) + ((bank_id - VMM_USER_FIRST) & 15) * 0x4000;
    }
    return bank_id * 4096;
}

int vmm_map_user_bank(int slot, int bank_id) {
    if (bank_id < 0 || bank_id >= VMM_NUM_BANKS) return 0;
    int win = (slot == 0) ? USER_WIN_A : USER_WIN_B;
    vmm_map_win(win, TILE_SHRAM, vmm_bank_sh_off(bank_id));
    return (slot == 0) ? USER_WIN_A_BASE : USER_WIN_B_BASE;
}
