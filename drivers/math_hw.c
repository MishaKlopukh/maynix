#include "math_hw.h"
#include "../kernel/vmm.h"
#include "../kernel/res.h"

#define DIV_PORTAL_BASE (0x0E00 + PORTAL_DIV * 32)
#define FPU_PORTAL_BASE (0x0E00 + PORTAL_FPU * 32)
#define MATH_OWNER (0x21000000 + hw_core_id())

static int mh_irq_save(void) {
    int en = peek(MMIO_INT_ENABLE);
    if (en) poke(MMIO_INT_ENABLE, 0);
    return en;
}

static void mh_irq_restore(int en) {
    if (en) poke(MMIO_INT_ENABLE, 1);
}

/* Restoring division without / or %: those operators can themselves lower to
 * these syscalls. Unsigned magnitudes also handle the most-negative integer. */
static int soft_divmod(int a, int b, int remainder) {
    unsigned int ua = (unsigned int)a, ub = (unsigned int)b;
    unsigned int q = 0, r = 0;
    int i;
    if (!b) return 0;
    if (a < 0) ua = 0 - ua;
    if (b < 0) ub = 0 - ub;
#ifdef __MAYN64__
    i = 63;
#else
    i = 31;
#endif
    for (; i >= 0; i--) {
        r = (r << 1) | ((ua >> i) & 1);
        if (r >= ub) { r -= ub; q |= (unsigned int)1 << i; }
    }
    if (remainder) return (int)(a < 0 ? 0 - r : r);
    return (int)(((a < 0) != (b < 0)) ? 0 - q : q);
}

int drv_sdiv(int a, int b) {
    int q = mh_irq_save();
    klock_acquire(KLOCK_DIV);
    int tile = res_acquire(MAYN_RES_DIV, 0, MATH_OWNER);
    if (tile < 0) { klock_release(KLOCK_DIV); mh_irq_restore(q); return soft_divmod(a, b, 0); }
    int saved = portal_cfg_get(PORTAL_DIV);
    portal_map(PORTAL_DIV, tile, 0);
    poke(DIV_PORTAL_BASE + 0, a);
    poke(DIV_PORTAL_BASE + 1, b);
    int r = peek(DIV_PORTAL_BASE + 6);
    portal_cfg_set(PORTAL_DIV, saved);
    res_release(tile, MATH_OWNER);
    klock_release(KLOCK_DIV);
    mh_irq_restore(q);
    return r;
}

int drv_smod(int a, int b) {
    int q = mh_irq_save();
    klock_acquire(KLOCK_DIV);
    int tile = res_acquire(MAYN_RES_DIV, 0, MATH_OWNER);
    if (tile < 0) { klock_release(KLOCK_DIV); mh_irq_restore(q); return soft_divmod(a, b, 1); }
    int saved = portal_cfg_get(PORTAL_DIV);
    portal_map(PORTAL_DIV, tile, 0);
    poke(DIV_PORTAL_BASE + 0, a);
    poke(DIV_PORTAL_BASE + 1, b);
    int r = peek(DIV_PORTAL_BASE + 7);
    portal_cfg_set(PORTAL_DIV, saved);
    res_release(tile, MATH_OWNER);
    klock_release(KLOCK_DIV);
    mh_irq_restore(q);
    return r;
}

int drv_fpu_itof(int x) {
    int q = mh_irq_save();
    klock_acquire(KLOCK_FPU);
    int tile = res_acquire(MAYN_RES_FPU, 0, MATH_OWNER);
    if (tile < 0) { klock_release(KLOCK_FPU); mh_irq_restore(q); return soft_fpu_itof(x); }
    int saved = portal_cfg_get(PORTAL_FPU);
    portal_map(PORTAL_FPU, tile, 0);
    poke(FPU_PORTAL_BASE + 0, x);
    int r = peek(FPU_PORTAL_BASE + 8);
    portal_cfg_set(PORTAL_FPU, saved);
    res_release(tile, MATH_OWNER);
    klock_release(KLOCK_FPU);
    mh_irq_restore(q);
    return r;
}

int drv_fpu_ftoi(int f) {
    int q = mh_irq_save();
    klock_acquire(KLOCK_FPU);
    int tile = res_acquire(MAYN_RES_FPU, 0, MATH_OWNER);
    if (tile < 0) { klock_release(KLOCK_FPU); mh_irq_restore(q); return soft_fpu_ftoi(f); }
    int saved = portal_cfg_get(PORTAL_FPU);
    portal_map(PORTAL_FPU, tile, 0);
    poke(FPU_PORTAL_BASE + 0, f);
    int r = peek(FPU_PORTAL_BASE + 9);
    portal_cfg_set(PORTAL_FPU, saved);
    res_release(tile, MATH_OWNER);
    klock_release(KLOCK_FPU);
    mh_irq_restore(q);
    return r;
}

int drv_fpu_add(int a, int b) {
    int q = mh_irq_save();
    klock_acquire(KLOCK_FPU);
    int tile = res_acquire(MAYN_RES_FPU, 0, MATH_OWNER);
    if (tile < 0) { klock_release(KLOCK_FPU); mh_irq_restore(q); return soft_fpu_add(a, b); }
    int saved = portal_cfg_get(PORTAL_FPU);
    portal_map(PORTAL_FPU, tile, 0);
    poke(FPU_PORTAL_BASE + 0, a);
    poke(FPU_PORTAL_BASE + 1, b);
    int r = peek(FPU_PORTAL_BASE + 4);
    portal_cfg_set(PORTAL_FPU, saved);
    res_release(tile, MATH_OWNER);
    klock_release(KLOCK_FPU);
    mh_irq_restore(q);
    return r;
}

int drv_fpu_sub(int a, int b) {
    int q = mh_irq_save();
    klock_acquire(KLOCK_FPU);
    int tile = res_acquire(MAYN_RES_FPU, 0, MATH_OWNER);
    if (tile < 0) { klock_release(KLOCK_FPU); mh_irq_restore(q); return soft_fpu_sub(a, b); }
    int saved = portal_cfg_get(PORTAL_FPU);
    portal_map(PORTAL_FPU, tile, 0);
    poke(FPU_PORTAL_BASE + 0, a);
    poke(FPU_PORTAL_BASE + 1, b);
    int r = peek(FPU_PORTAL_BASE + 5);
    portal_cfg_set(PORTAL_FPU, saved);
    res_release(tile, MATH_OWNER);
    klock_release(KLOCK_FPU);
    mh_irq_restore(q);
    return r;
}

int drv_fpu_mul(int a, int b) {
    int q = mh_irq_save();
    klock_acquire(KLOCK_FPU);
    int tile = res_acquire(MAYN_RES_FPU, 0, MATH_OWNER);
    if (tile < 0) { klock_release(KLOCK_FPU); mh_irq_restore(q); return soft_fpu_mul(a, b); }
    int saved = portal_cfg_get(PORTAL_FPU);
    portal_map(PORTAL_FPU, tile, 0);
    poke(FPU_PORTAL_BASE + 0, a);
    poke(FPU_PORTAL_BASE + 1, b);
    int r = peek(FPU_PORTAL_BASE + 6);
    portal_cfg_set(PORTAL_FPU, saved);
    res_release(tile, MATH_OWNER);
    klock_release(KLOCK_FPU);
    mh_irq_restore(q);
    return r;
}

int drv_fpu_div(int a, int b) {
    int q = mh_irq_save();
    klock_acquire(KLOCK_FPU);
    int tile = res_acquire(MAYN_RES_FPU, 0, MATH_OWNER);
    if (tile < 0) { klock_release(KLOCK_FPU); mh_irq_restore(q); return soft_fpu_div(a, b); }
    int saved = portal_cfg_get(PORTAL_FPU);
    portal_map(PORTAL_FPU, tile, 0);
    poke(FPU_PORTAL_BASE + 0, a);
    poke(FPU_PORTAL_BASE + 1, b);
    int r = peek(FPU_PORTAL_BASE + 7);
    portal_cfg_set(PORTAL_FPU, saved);
    res_release(tile, MATH_OWNER);
    klock_release(KLOCK_FPU);
    mh_irq_restore(q);
    return r;
}
