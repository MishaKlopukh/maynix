#include "vmm.h"
#include "res.h"
#include "bank_layout.h"

int g_win_tile[VMM_NUM_WINS];
int g_win_off[VMM_NUM_WINS];
int g_win_pinned[VMM_NUM_WINS];
int g_bank_owner[VMM_NUM_BANKS];
static int g_vmm_shram_ready;

static int vmm_irq_save(void) {
    int en = *(int *)MMIO_INT_ENABLE;
    if (en) *(int *)MMIO_INT_ENABLE = 0;
    return en;
}

static void vmm_irq_restore(int en) {
    if (en) *(int *)MMIO_INT_ENABLE = 1;
}

int vmm_bank_owner_get(int bank_id) {
    if (bank_id < 0 || bank_id >= VMM_NUM_BANKS) return 0;
    if (g_vmm_shram_ready) return peek(VMM_BANK_OWNER_SH + bank_id);
    return g_bank_owner[bank_id];
}

static void vmm_bank_owner_set(int bank_id, int val) {
    if (bank_id < 0 || bank_id >= VMM_NUM_BANKS) return;
    if (g_vmm_shram_ready) poke(VMM_BANK_OWNER_SH + bank_id, val);
    g_bank_owner[bank_id] = val;
}

void vmm_map_win(int win, int tile, int offset) {
    if (win < 0 || win >= VMM_NUM_WINS) return;
    int irq_en = *(int *)MMIO_INT_ENABLE;
    *(int *)MMIO_INT_ENABLE = 0;
    mux_map(win, tile, offset);
    g_win_tile[win] = tile;
    g_win_off[win]  = offset;
    *(int *)MMIO_INT_ENABLE = irq_en;
}

void vmm_init(void) {
    int i;
    g_vmm_shram_ready = 0;
    for (i = 0; i < VMM_NUM_WINS; i++) {
        g_win_tile[i] = 0;
        g_win_off[i] = 0;
        g_win_pinned[i] = 0;
    }
    vmm_map_win(SHRAM_WIN,   TILE_SHRAM, 0);      g_win_pinned[SHRAM_WIN] = 1;
    vmm_map_win(MBOX0_WIN,   TILE_MBOX0, 0);      g_win_pinned[MBOX0_WIN] = 1;
    vmm_map_win(SCRATCH_WIN, TILE_DMA,   0);      g_win_pinned[SCRATCH_WIN] = 0;
    vmm_map_win(BLK_WIN,     TILE_BLK,   0);      g_win_pinned[BLK_WIN] = 1;
    vmm_map_win(MFS_WIN,     TILE_SHRAM, MFS_CACHE_SH_OFF); g_win_pinned[MFS_WIN] = 1;
    vmm_map_win(USER_WIN_A,  TILE_SHRAM, 0x8000); g_win_pinned[USER_WIN_A] = 0;
    vmm_map_win(USER_WIN_B,  TILE_SHRAM, 0x9000); g_win_pinned[USER_WIN_B] = 0;
    vmm_map_win(GFX_WIN,     TILE_FB,    0);      g_win_pinned[GFX_WIN] = 0;

    g_bank_owner[0] = -2;
    g_bank_owner[1] = -2;
    for (i = 2; i < VMM_USER_FIRST; i++) g_bank_owner[i] = -1;
    for (i = VMM_USER_FIRST; i < VMM_NUM_BANKS; i++) g_bank_owner[i] = 0;
}

/* Bootstrap maps SHRAM before discovery; replace device mappings afterward. */
void vmm_map_discovered(void) {
    int tile = res_tile(MAYN_RES_MBOX, 0);
    if (tile >= 0) vmm_map_win(MBOX0_WIN, tile, 0);
    tile = res_tile(MAYN_RES_STORAGE, 0);
    if (tile >= 0) vmm_map_win(BLK_WIN, tile, 0);
    tile = res_tile(MAYN_RES_DISPLAY, 0);
    if (tile >= 0) vmm_map_win(GFX_WIN, tile, 0);
}

void vmm_init_shram(void) {
    if (g_hw.shram_words < 0x140000) return;
    int i;
    for (i = 0; i < 64; i++) {
        poke(VMM_BANK_OWNER_SH + i, (i < VMM_NUM_BANKS) ? g_bank_owner[i] : 0);
    }
    g_vmm_shram_ready = 1;
}

int vmm_bank_words(void) {
    return g_hw.shram_words < 0x140000 ? 4096 : VMM_BANK_WORDS;
}

int vmm_bank_alloc(int owner_pid) {
    int i;
    if (owner_pid <= 0 && owner_pid != VMM_OWNER_SHM) owner_pid = 1;
    int q = vmm_irq_save();
    klock_acquire(KLOCK_SYS);
    for (i = VMM_USER_FIRST; i < VMM_NUM_BANKS; i++) {
        int off = vmm_bank_sh_off(i);
        if (off < 0 || g_hw.shram_words <= 0 || off > g_hw.shram_words - vmm_bank_words()) break;
        if (vmm_bank_owner_get(i) == 0) {
            vmm_bank_owner_set(i, owner_pid);
            klock_release(KLOCK_SYS);
            vmm_irq_restore(q);
            return i;
        }
    }
    klock_release(KLOCK_SYS);
    vmm_irq_restore(q);
    return -1;
}

int vmm_bank_free(int bank_id) {
    if (bank_id < VMM_USER_FIRST || bank_id >= VMM_NUM_BANKS) return -1;
    int q = vmm_irq_save();
    klock_acquire(KLOCK_SYS);
    vmm_bank_owner_set(bank_id, 0);
    klock_release(KLOCK_SYS);
    vmm_irq_restore(q);
    return 0;
}

int vmm_bank_free_owned(int bank_id, int owner_pid) {
    if (bank_id < VMM_USER_FIRST || bank_id >= VMM_NUM_BANKS) return -1;
    int q = vmm_irq_save();
    klock_acquire(KLOCK_SYS);
    int o = vmm_bank_owner_get(bank_id);
    if (o == 0 || (owner_pid != 0 && o != owner_pid)) {
        klock_release(KLOCK_SYS);
        vmm_irq_restore(q);
        return -1;
    }
    vmm_bank_owner_set(bank_id, 0);
    klock_release(KLOCK_SYS);
    vmm_irq_restore(q);
    return 0;
}

int vmm_bank_sh_off(int bank_id) {
    if (bank_id < VMM_USER_FIRST || bank_id >= VMM_NUM_BANKS) return -1;
    return bank_layout_offset(g_hw.shram_words, VMM_BANK_WORDS, bank_id - VMM_USER_FIRST);
}

int vmm_map_user_bank(int slot, int bank_id) {
    if (slot < 0 || slot > 1) return 0;
    if (bank_id < VMM_USER_FIRST || bank_id >= VMM_NUM_BANKS ||
        vmm_bank_owner_get(bank_id) == 0 || vmm_bank_sh_off(bank_id) < 0) return 0;
    int win = (slot == 0) ? USER_WIN_A : USER_WIN_B;
    vmm_map_win(win, TILE_SHRAM, vmm_bank_sh_off(bank_id));
    return (slot == 0) ? USER_WIN_A_BASE : USER_WIN_B_BASE;
}

int vmm_map_user_bank_owned(int slot, int bank_id, int owner_pid) {
    if (slot < 0 || slot > 1) return 0;
    if (bank_id < VMM_USER_FIRST || bank_id >= VMM_NUM_BANKS) return 0;
    int o = vmm_bank_owner_get(bank_id);
    if (o == 0 || vmm_bank_sh_off(bank_id) < 0) return 0;
    if (owner_pid != 0 && o != owner_pid && o != VMM_OWNER_SHM) return 0;
    int win = (slot == 0) ? USER_WIN_A : USER_WIN_B;
    /* Additional safety: validate that bank is actually usable */
    int offset = vmm_bank_sh_off(bank_id);
    if (offset >= g_hw.shram_words) return 0;
    vmm_map_win(win, TILE_SHRAM, offset);
    return (slot == 0) ? USER_WIN_A_BASE : USER_WIN_B_BASE;
}
