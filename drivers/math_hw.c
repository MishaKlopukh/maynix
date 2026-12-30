#include "math_hw.h"
#include "../kernel/vmm.h"
#include "../kernel/res.h"

#define DIV_PORTAL_BASE (0x0E00 + PORTAL_DIV * 32)
#define FPU_PORTAL_BASE (0x0E00 + PORTAL_FPU * 32)

static int mh_irq_save(void) {
    int en = peek(MMIO_INT_ENABLE);
    if (en) poke(MMIO_INT_ENABLE, 0);
    return en;
}

static void mh_irq_restore(int en) {
    if (en) poke(MMIO_INT_ENABLE, 1);
}

int drv_sdiv(int a, int b) {
    int q = mh_irq_save();
    klock_acquire(KLOCK_DIV);
    portal_map(PORTAL_DIV, TILE_DIV, 0);
    poke(DIV_PORTAL_BASE + 0, a);
    poke(DIV_PORTAL_BASE + 1, b);
    int r = peek(DIV_PORTAL_BASE + 6);
    portal_unmap(PORTAL_DIV);
    klock_release(KLOCK_DIV);
    mh_irq_restore(q);
    return r;
}

int drv_smod(int a, int b) {
    int q = mh_irq_save();
    klock_acquire(KLOCK_DIV);
    portal_map(PORTAL_DIV, TILE_DIV, 0);
    poke(DIV_PORTAL_BASE + 0, a);
    poke(DIV_PORTAL_BASE + 1, b);
    int r = peek(DIV_PORTAL_BASE + 7);
    portal_unmap(PORTAL_DIV);
    klock_release(KLOCK_DIV);
    mh_irq_restore(q);
    return r;
}

int drv_fpu_itof(int x) {
    int q = mh_irq_save();
    klock_acquire(KLOCK_FPU);
    portal_map(PORTAL_FPU, TILE_FPU, 0);
    poke(FPU_PORTAL_BASE + 0, x);
    int r = peek(FPU_PORTAL_BASE + 8);
    portal_unmap(PORTAL_FPU);
    klock_release(KLOCK_FPU);
    mh_irq_restore(q);
    return r;
}

int drv_fpu_ftoi(int f) {
    int q = mh_irq_save();
    klock_acquire(KLOCK_FPU);
    portal_map(PORTAL_FPU, TILE_FPU, 0);
    poke(FPU_PORTAL_BASE + 0, f);
    int r = peek(FPU_PORTAL_BASE + 9);
    portal_unmap(PORTAL_FPU);
    klock_release(KLOCK_FPU);
    mh_irq_restore(q);
    return r;
}

int drv_fpu_add(int a, int b) {
    int q = mh_irq_save();
    klock_acquire(KLOCK_FPU);
    portal_map(PORTAL_FPU, TILE_FPU, 0);
    poke(FPU_PORTAL_BASE + 0, a);
    poke(FPU_PORTAL_BASE + 1, b);
    int r = peek(FPU_PORTAL_BASE + 4);
    portal_unmap(PORTAL_FPU);
    klock_release(KLOCK_FPU);
    mh_irq_restore(q);
    return r;
}

int drv_fpu_sub(int a, int b) {
    int q = mh_irq_save();
    klock_acquire(KLOCK_FPU);
    portal_map(PORTAL_FPU, TILE_FPU, 0);
    poke(FPU_PORTAL_BASE + 0, a);
    poke(FPU_PORTAL_BASE + 1, b);
    int r = peek(FPU_PORTAL_BASE + 5);
    portal_unmap(PORTAL_FPU);
    klock_release(KLOCK_FPU);
    mh_irq_restore(q);
    return r;
}

int drv_fpu_mul(int a, int b) {
    int q = mh_irq_save();
    klock_acquire(KLOCK_FPU);
    portal_map(PORTAL_FPU, TILE_FPU, 0);
    poke(FPU_PORTAL_BASE + 0, a);
    poke(FPU_PORTAL_BASE + 1, b);
    int r = peek(FPU_PORTAL_BASE + 6);
    portal_unmap(PORTAL_FPU);
    klock_release(KLOCK_FPU);
    mh_irq_restore(q);
    return r;
}

int drv_fpu_div(int a, int b) {
    int q = mh_irq_save();
    klock_acquire(KLOCK_FPU);
    portal_map(PORTAL_FPU, TILE_FPU, 0);
    poke(FPU_PORTAL_BASE + 0, a);
    poke(FPU_PORTAL_BASE + 1, b);
    int r = peek(FPU_PORTAL_BASE + 7);
    portal_unmap(PORTAL_FPU);
    klock_release(KLOCK_FPU);
    mh_irq_restore(q);
    return r;
}
