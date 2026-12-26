#include "math_hw.h"
#include "../kernel/vmm.h"

int drv_sdiv(int a, int b) {
    vmm_map_win(SCRATCH_WIN, TILE_DIV, 0);
    poke(SCRATCH_BASE + 0, a);
    poke(SCRATCH_BASE + 1, b);
    return peek(SCRATCH_BASE + 6);
}

int drv_smod(int a, int b) {
    vmm_map_win(SCRATCH_WIN, TILE_DIV, 0);
    poke(SCRATCH_BASE + 0, a);
    poke(SCRATCH_BASE + 1, b);
    return peek(SCRATCH_BASE + 7);
}

int drv_fpu_itof(int x) {
    vmm_map_win(SCRATCH_WIN, TILE_FPU, 0);
    poke(SCRATCH_BASE + 0, x);
    return peek(SCRATCH_BASE + 8);
}

int drv_fpu_ftoi(int f) {
    vmm_map_win(SCRATCH_WIN, TILE_FPU, 0);
    poke(SCRATCH_BASE + 0, f);
    return peek(SCRATCH_BASE + 9);
}

int drv_fpu_add(int a, int b) {
    vmm_map_win(SCRATCH_WIN, TILE_FPU, 0);
    poke(SCRATCH_BASE + 0, a);
    poke(SCRATCH_BASE + 1, b);
    return peek(SCRATCH_BASE + 4);
}

int drv_fpu_sub(int a, int b) {
    vmm_map_win(SCRATCH_WIN, TILE_FPU, 0);
    poke(SCRATCH_BASE + 0, a);
    poke(SCRATCH_BASE + 1, b);
    return peek(SCRATCH_BASE + 5);
}

int drv_fpu_mul(int a, int b) {
    vmm_map_win(SCRATCH_WIN, TILE_FPU, 0);
    poke(SCRATCH_BASE + 0, a);
    poke(SCRATCH_BASE + 1, b);
    return peek(SCRATCH_BASE + 6);
}

int drv_fpu_div(int a, int b) {
    vmm_map_win(SCRATCH_WIN, TILE_FPU, 0);
    poke(SCRATCH_BASE + 0, a);
    poke(SCRATCH_BASE + 1, b);
    return peek(SCRATCH_BASE + 7);
}
