#include "math_hw.h"
#include "../kernel/vmm.h"

#define DIV_PORTAL_BASE (0x0E00 + PORTAL_DIV * 32)
#define FPU_PORTAL_BASE (0x0E00 + PORTAL_FPU * 32)

int drv_sdiv(int a, int b) {
    portal_map(PORTAL_DIV, TILE_DIV, 0);
    poke(DIV_PORTAL_BASE + 0, a);
    poke(DIV_PORTAL_BASE + 1, b);
    int r = peek(DIV_PORTAL_BASE + 6);
    portal_unmap(PORTAL_DIV);
    return r;
}

int drv_smod(int a, int b) {
    portal_map(PORTAL_DIV, TILE_DIV, 0);
    poke(DIV_PORTAL_BASE + 0, a);
    poke(DIV_PORTAL_BASE + 1, b);
    int r = peek(DIV_PORTAL_BASE + 7);
    portal_unmap(PORTAL_DIV);
    return r;
}

int drv_fpu_itof(int x) {
    portal_map(PORTAL_FPU, TILE_FPU, 0);
    poke(FPU_PORTAL_BASE + 0, x);
    int r = peek(FPU_PORTAL_BASE + 8);
    portal_unmap(PORTAL_FPU);
    return r;
}

int drv_fpu_ftoi(int f) {
    portal_map(PORTAL_FPU, TILE_FPU, 0);
    poke(FPU_PORTAL_BASE + 0, f);
    int r = peek(FPU_PORTAL_BASE + 9);
    portal_unmap(PORTAL_FPU);
    return r;
}

int drv_fpu_add(int a, int b) {
    portal_map(PORTAL_FPU, TILE_FPU, 0);
    poke(FPU_PORTAL_BASE + 0, a);
    poke(FPU_PORTAL_BASE + 1, b);
    int r = peek(FPU_PORTAL_BASE + 4);
    portal_unmap(PORTAL_FPU);
    return r;
}

int drv_fpu_sub(int a, int b) {
    portal_map(PORTAL_FPU, TILE_FPU, 0);
    poke(FPU_PORTAL_BASE + 0, a);
    poke(FPU_PORTAL_BASE + 1, b);
    int r = peek(FPU_PORTAL_BASE + 5);
    portal_unmap(PORTAL_FPU);
    return r;
}

int drv_fpu_mul(int a, int b) {
    portal_map(PORTAL_FPU, TILE_FPU, 0);
    poke(FPU_PORTAL_BASE + 0, a);
    poke(FPU_PORTAL_BASE + 1, b);
    int r = peek(FPU_PORTAL_BASE + 6);
    portal_unmap(PORTAL_FPU);
    return r;
}

int drv_fpu_div(int a, int b) {
    portal_map(PORTAL_FPU, TILE_FPU, 0);
    poke(FPU_PORTAL_BASE + 0, a);
    poke(FPU_PORTAL_BASE + 1, b);
    int r = peek(FPU_PORTAL_BASE + 7);
    portal_unmap(PORTAL_FPU);
    return r;
}
