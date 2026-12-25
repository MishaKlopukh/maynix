#ifndef MAYNIX_DRV_SMP_H
#define MAYNIX_DRV_SMP_H

#include "../kernel/vmm.h"

/* ============================================================================
 * MAYNIX Multiprocessor (SMP) & Core Control Driver (Tile 0x380 + k)
 * ============================================================================ */

#define SMP_JOB_BASE (SHRAM_BASE + 0x100)

static int drv_core_is_halted(int cid) {
    vmm_map_win(SCRATCH_WIN, TILE_CORE_CTRL0 + cid, 0);
    return peek(SCRATCH_BASE + CCTRL_HALTED);
}

static void drv_core_send_ipi(int cid, int mask) {
    vmm_map_win(SCRATCH_WIN, TILE_CORE_CTRL0 + cid, 0);
    poke(SCRATCH_BASE + CCTRL_IPI, mask);
}

static void drv_core_boot_program(int cid, int *code, int n_words, int entry_addr,
                                  int irq_vec, int irq_en) {
    int i;
    vmm_map_win(SCRATCH_WIN, TILE_CORE_CTRL0 + cid, 0);
    poke(SCRATCH_BASE + CCTRL_RST, 1);
    poke(SCRATCH_BASE + CCTRL_LOAD_ADDR, 0);
    poke(SCRATCH_BASE + CCTRL_LOAD_DATA, entry_addr);
    poke(SCRATCH_BASE + CCTRL_LOAD_ADDR, entry_addr);
    for (i = 0; i < n_words; i++) poke(SCRATCH_BASE + CCTRL_LOAD_DATA, code[i]);
    if (irq_vec != 0) {
        poke(SCRATCH_BASE + CCTRL_INT_VEC, irq_vec);
        poke(SCRATCH_BASE + CCTRL_INT_EN, irq_en);
    }
    poke(SCRATCH_BASE + CCTRL_RST, 0);
}

/* Dispatch a single SMP job to an active worker core via Mailbox 0 / 1 */
static int drv_smp_run(int slot, int op, int a, int b, int *out_wid) {
    int ptr = SMP_JOB_BASE + slot * 8;
    poke(ptr + 0, op);
    poke(ptr + 1, a);
    poke(ptr + 2, b);
    poke(ptr + 3, 0);
    poke(ptr + 4, 0);
    poke(MBOX0_BASE + 0, slot);
    vmm_map_win(SCRATCH_WIN, TILE_MBOX0 + 1, 0);
    int done_slot = peek(SCRATCH_BASE + 1);
    int rptr = SMP_JOB_BASE + done_slot * 8;
    if (out_wid) *out_wid = peek(rptr + 4);
    return peek(rptr + 3);
}

/* Dispatch N jobs in parallel across all active worker cores and reduce sum */
static int drv_smp_parallel_map(int n_jobs, int op, int *out_cores_used) {
    int j;
    for (j = 0; j < n_jobs; j++) {
        int ptr = SMP_JOB_BASE + j * 8;
        poke(ptr + 0, op);
        poke(ptr + 1, j + 1);
        poke(ptr + 2, j + 1);
        poke(ptr + 3, 0);
        poke(ptr + 4, 0);
        poke(MBOX0_BASE + 0, j);
    }
    vmm_map_win(SCRATCH_WIN, TILE_MBOX0 + 1, 0);
    int sum = 0;
    int cmask = 0;
    for (j = 0; j < n_jobs; j++) {
        int done = peek(SCRATCH_BASE + 1);
        int rptr = SMP_JOB_BASE + done * 8;
        sum += peek(rptr + 3);
        int wid = peek(rptr + 4);
        if (wid >= 0 && wid < 16) cmask |= (1 << wid);
    }
    if (out_cores_used) *out_cores_used = cmask;
    return sum;
}

#endif
