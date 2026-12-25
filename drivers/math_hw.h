#ifndef MAYNIX_DRV_MATH_H
#define MAYNIX_DRV_MATH_H

#include "../kernel/vmm.h"
#include "../kernel/res.h"

/* ============================================================================
 * MAYNIX Hardware Divider (Tile 0x600) & IEEE-754 FPU (Tile 0x700) Drivers
 * ============================================================================ */

static int drv_sdiv(int a, int b) {
    vmm_map_win(SCRATCH_WIN, TILE_DIV, 0);
    poke(SCRATCH_BASE + 0, a);
    poke(SCRATCH_BASE + 1, b);
    return peek(SCRATCH_BASE + 6);
}

static int drv_smod(int a, int b) {
    vmm_map_win(SCRATCH_WIN, TILE_DIV, 0);
    poke(SCRATCH_BASE + 0, a);
    poke(SCRATCH_BASE + 1, b);
    return peek(SCRATCH_BASE + 7);
}

static int drv_fpu_itof(int x) {
    vmm_map_win(SCRATCH_WIN, TILE_FPU, 0);
    poke(SCRATCH_BASE + 0, x);
    return peek(SCRATCH_BASE + 8);
}

static int drv_fpu_ftoi(int f) {
    vmm_map_win(SCRATCH_WIN, TILE_FPU, 0);
    poke(SCRATCH_BASE + 0, f);
    return peek(SCRATCH_BASE + 9);
}

static int drv_fpu_add(int a, int b) {
    vmm_map_win(SCRATCH_WIN, TILE_FPU, 0);
    poke(SCRATCH_BASE + 0, a);
    poke(SCRATCH_BASE + 1, b);
    return peek(SCRATCH_BASE + 4);
}

static int drv_fpu_sub(int a, int b) {
    vmm_map_win(SCRATCH_WIN, TILE_FPU, 0);
    poke(SCRATCH_BASE + 0, a);
    poke(SCRATCH_BASE + 1, b);
    return peek(SCRATCH_BASE + 5);
}

static int drv_fpu_mul(int a, int b) {
    vmm_map_win(SCRATCH_WIN, TILE_FPU, 0);
    poke(SCRATCH_BASE + 0, a);
    poke(SCRATCH_BASE + 1, b);
    return peek(SCRATCH_BASE + 6);
}

static int drv_fpu_div(int a, int b) {
    vmm_map_win(SCRATCH_WIN, TILE_FPU, 0);
    poke(SCRATCH_BASE + 0, a);
    poke(SCRATCH_BASE + 1, b);
    return peek(SCRATCH_BASE + 7);
}

#endif
