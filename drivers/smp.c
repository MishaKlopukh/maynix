/* ============================================================================
 * MAYNIX True Symmetric Multiprocessing (SMP) Kernel Driver (drivers/smp.c)
 *
 *   Single-image SMP: Core 0 (BSP) boots Cores 1..N-1 with the EXACT SAME
 *   MAYNIX kernel image from Core 0's LRAM via shared System Control.
 *   Every AP core enters `smp_ap_main()`, claims READY tasks/MEXE binaries
 *   from the spinlock-protected SHRAM run queue, and executes them natively
 *   in true hardware parallelism alongside Core 0!
 * ============================================================================ */

#include "smp.h"
#include "dma.h"
#include "../include/maynix/exec.h"
#include "../kernel/vmm.h"
#include "../kernel/res.h"
#include "../kernel/fs.h"
#include "../kernel/io.h"
#include "../kernel/proc.h"
#include "../kernel/syscall.h"

/* Per-core private LRAM arguments & provisioned hardware tile IDs */
static int g_ap_arg0;
static int g_ap_arg1;
static int g_ap_div;
static int g_ap_fpu;
static int g_ap_xalu;
static int g_ap_pid;
static int g_ap_rq_slot;
static int g_ap_ctx;

static int core_portal(int cid) {
    portal_map(3, TILE_SYSCTRL, SYS_CORE_BASE + cid * SYS_CORE_STRIDE);
    return portal_addr(3, 0);
}

int smp_cur_arg0(void)    { return g_ap_arg0; }
int smp_cur_arg1(void)    { return g_ap_arg1; }
int smp_cur_div(void)     { return g_ap_div; }
int smp_cur_fpu(void)     { return g_ap_fpu; }
int smp_cur_xalu(void)    { return g_ap_xalu; }
int smp_cur_pid(void)     { return g_ap_pid; }
int smp_cur_rq_slot(void) { return g_ap_rq_slot; }
int smp_cur_is_preempt(void) {
    if (g_ap_rq_slot < 0) return 0;
    return (peek(SMP_RQ_BASE + g_ap_rq_slot * 16 + 10) & (SMP_CTX_F_PREEMPT << 24)) ? 1 : 0;
}
int smp_check_killed(void) {
    if (g_ap_rq_slot < 0) return 0;
    return (peek(SMP_RQ_BASE + g_ap_rq_slot * 16 + 10) >> 16) & 0x7F;
}

void smp_mark_core_state(int cid, int st) {
    if (cid < 0 || cid >= SMP_MAX_CORES) return;
    poke(SMP_CORE_TABLE + cid * 8 + 0, st);
}

int smp_core_state(int cid) {
    if (cid < 0 || cid >= SMP_MAX_CORES) return SMP_CORE_OFFLINE;
    return peek(SMP_CORE_TABLE + cid * 8 + 0);
}

int smp_core_jobs(int cid) {
    if (cid < 0 || cid >= SMP_MAX_CORES) return 0;
    return peek(SMP_CORE_TABLE + cid * 8 + 1);
}

/* Boot all secondary cores (1..N-1) with the running MAYNIX kernel image */
void drv_smp_boot_all(void) {
    int nc = hw_core_count();
    if (nc > SMP_MAX_CORES) nc = SMP_MAX_CORES;
    int i;
    vmm_map_win(SHRAM_WIN, TILE_SHRAM, 0);
    poke(SMP_SHUTDOWN, 0);
    poke(SMP_NEXT_PID, 2048); /* Strictly above Core 0 MAX_PROCS (1024) */
    for (i = 0; i < SMP_MAX_CORES; i++) {
        poke(SMP_CORE_TABLE + i * 8 + 0, SMP_CORE_OFFLINE);
        poke(SMP_CORE_TABLE + i * 8 + 1, 0);
        poke(SMP_CORE_TABLE + i * 8 + 2, 0);
    }
    poke(SMP_CORE_TABLE + 0, SMP_CORE_BSP);
    for (i = 0; i < SMP_RQ_SLOTS; i++) {
        poke(SMP_RQ_BASE + i * 16 + 0, SMP_TASK_FREE);
        poke(SMP_PARENTS + i, 0);
    }

    if (nc <= 1 || g_boot_kern_words <= 0) return;

    int klen = g_boot_kern_words;
    if (klen > 0xF800) klen = 0xF800;

    /* Keep each AP in reset until its private copy is complete. Start a
     * batch before waiting so independent controllers can run in parallel. */
    int width = g_hw.has_dma;
    if (width < 1) width = 1;
    if (width > RES_MAX_UNITS) width = RES_MAX_UNITS;
    int cid, units[RES_MAX_UNITS];
    for (cid = 1; cid < nc; cid += width) {
        int count = nc - cid;
        if (count > width) count = width;
        for (i = 0; i < count; i++) {
            int target = cid + i;
            int p = core_portal(target);
            poke(p + CCTRL_RST, 1);
            poke(p + CCTRL_LOAD_ADDR, 0);
            poke(p + CCTRL_LOAD_DATA, 0x0F00);
            units[i] = drv_dma_start_copy(0, 0x0F00, target, 0x0F00, klen - 0x0F00);
            if (units[i] < 0) {
                poke(p + CCTRL_LOAD_ADDR, 0x0F00);
                int addr;
                for (addr = 0x0F00; addr < klen; addr++)
                    poke(p + CCTRL_LOAD_DATA, peek(addr));
            }
        }
        for (i = 0; i < count; i++) {
            if (units[i] >= 0) drv_dma_finish(units[i]);
            int p = core_portal(cid + i);
            poke(p + CCTRL_RST, 0);
        }
    }

    /* Wait briefly for APs to come online */
    int spins = 0;
    while (spins < 50000) {
        int ready = 1;
        for (cid = 1; cid < nc; cid++) {
            if (smp_core_state(cid) == SMP_CORE_OFFLINE) { ready = 0; break; }
        }
        if (ready) break;
        spins++;
    }
}

/* Application Processor (Core 1..N-1) SMP Kernel Scheduler Loop */
void smp_ap_main(void) {
    int cid = hw_core_id();
    int w;
    for (w = 0; w < VMM_NUM_WINS; w++) {
        g_win_tile[w] = 0;
        g_win_off[w] = 0;
    }
    vmm_map_win(SHRAM_WIN, TILE_SHRAM, 0);
    res_core_attach();
    vmm_map_win(MFS_WIN, TILE_SHRAM, MFS_CACHE_SH_OFF);
    mfs_ap_attach();
    io_reset();
    g_ap_pid = 0;
    g_ap_rq_slot = -1;
    g_ap_ctx = -1;

    smp_mark_core_state(cid, SMP_CORE_IDLE);
    int skip_cnt = 0;
    int nc = hw_core_count();

    while (1) {
        if (peek(SMP_SHUTDOWN) != 0) {
            smp_mark_core_state(cid, SMP_CORE_HALTED);
            halt();
        }

        int claimed = -1;
        int deferred = 0;
        int best_prio = 99;
        int c_div = -1, c_fpu = -1, c_xalu = -1;
        int i;
        for (i = 0; i < SMP_RQ_SLOTS; i++) {
            int base = SMP_RQ_BASE + i * 16;
            if (peek(base + 0) != SMP_TASK_READY) continue;
            int pr = peek(base + 9) & 3;
            if (pr >= best_prio) continue;
            if (skip_cnt < 32) {
                int my_jobs = smp_core_jobs(cid);
                int oc, lesser = 0;
                for (oc = 1; oc < nc && oc < SMP_MAX_CORES; oc++) {
                    if (oc != cid && smp_core_state(oc) == SMP_CORE_IDLE && smp_core_jobs(oc) < my_jobs) {
                        lesser = 1;
                        break;
                    }
                }
                if (lesser) {
                    deferred = 1;
                    break;
                }
            }
            int pid = peek(base + 1);
            int rmask = (peek(base + 9) >> 4) & 255;
            res_lock();
            if (peek(base + 0) == SMP_TASK_READY) {
                poke(base + 0, SMP_TASK_RUNNING);
                poke(base + 7, cid);
                res_unlock();
                if (res_acquire_mask(rmask, pid + 1, &c_div, &c_fpu, &c_xalu) == 0) {
                    claimed = i;
                    best_prio = pr;
                    break;
                } else {
                    poke(base + 7, -1);
                    poke(base + 0, SMP_TASK_READY);
                }
            } else {
                res_unlock();
            }
        }

        if (claimed < 0) {
            if (deferred) skip_cnt++;
            else skip_cnt = 0;
            for (w = 0; w < 8; w++) {}
            continue;
        }
        skip_cnt = 0;

        int base   = SMP_RQ_BASE + claimed * 16;
        int pid    = peek(base + 1);
        int kind   = peek(base + 2);
        int target = peek(base + 3);
        int arg0   = peek(base + 4);
        int arg1   = peek(base + 5);

        g_ap_div  = c_div;
        g_ap_fpu  = c_fpu;
        g_ap_xalu = c_xalu;
        g_ap_pid  = pid;
        g_ap_rq_slot = claimed;
        g_ap_ctx  = -1;
        if (kind != SMP_KIND_MEX2) {
            poke(base + 10, (c_div & 15) | ((c_fpu & 15) << 4) | ((c_xalu & 15) << 8));
        }

        smp_mark_core_state(cid, SMP_CORE_RUN);
        poke(SMP_CORE_TABLE + cid * 8 + 2, pid);

        int t0 = hw_cycles();
        int rc = -1;

        if (kind == SMP_KIND_FN) {
            g_ap_arg0 = arg0;
            g_ap_arg1 = arg1;
            rc = call_addr(target);
        } else if (kind == SMP_KIND_MEX2) {
            int mslot = arg1 & 0xFFFF;
            int ctx_idx = (arg1 >> 16) & 0xFFFF;
            g_ap_ctx = (ctx_idx == 0xFFFF) ? -1 : ctx_idx;
            ksys_ap_enter(g_ap_ctx);
            vmm_map_win(USER_WIN_A, TILE_SHRAM, arg0);
            rc = ksys_call_mexe(target);
            ksys_ap_exit(g_ap_ctx, mslot);
        } else if (kind == SMP_KIND_USER_FN) {
            mux_map(USER_WIN_A, TILE_SHRAM, arg1);
            int (*ufn)(int, int, int, int) = (int (*)(int, int, int, int))target;
            rc = ufn(arg0, c_div, c_fpu, c_xalu);
        } else if (kind == SMP_KIND_MEXE) {
            int stage_addr = arg0;
            int sz         = arg1;
            if (stage_addr > 0 && sz >= MEXE_HDR_WORDS) {
                int want_arch = hw_is_64bit() ? 64 : 32;
                int magic     = peek(stage_addr + 0);
                int arch      = peek(stage_addr + 1);
                int entry_off = peek(stage_addr + 2);
                int nwords    = peek(stage_addr + 3);
                if (magic == MEXE_MAGIC && arch == want_arch && nwords > 0 && nwords <= MEXE_MAX_WORDS) {
                    int k;
                    for (k = 0; k < nwords; k++) g_exec_buf[k] = peek(stage_addr + MEXE_HDR_WORDS + k);
                    rc = call_addr((int)(g_exec_buf + entry_off));
                } else if (magic == MEXE_MAGIC_SH && arch == want_arch && nwords > 0 && nwords <= 512 && g_hw.shram_words >= 0x40000 &&
                           cid <= (g_hw.shram_words >= 0x1000000 ? 8 : 4)) {
                    int ap_sh = (g_hw.shram_words >= 0x1000000) ? (0xD20000 + (cid & 7) * 0x20000)
                              : (g_hw.shram_words >= 0x140000)  ? (g_hw.shram_words - 0x20000 + (cid & 3) * 0x8000)
                              : (g_hw.shram_words - 0x8000 + (cid & 3) * 0x2000);
                    mux_map(USER_WIN_A, TILE_SHRAM, ap_sh);
                    int k;
                    for (k = 0; k < nwords; k++) poke(MEXE_SHRAM_BASE + k, peek(stage_addr + MEXE_HDR_WORDS + k));
                    rc = call_addr(MEXE_SHRAM_BASE + entry_off);
                }
            }
        }

        res_release_pid(pid + 1);
        int dt = hw_cycles() - t0;
        poke(base + 6, rc);
        poke(base + 8, dt);
        int child;
        for (child = 0; child < SMP_RQ_SLOTS; child++) {
            if (peek(SMP_PARENTS + child) == pid) poke(SMP_PARENTS + child, 0);
        }
        poke(base + 0, SMP_TASK_DONE);
        smp_wake_signal(1); /* WCHAN_WAIT */

        int jobs = peek(SMP_CORE_TABLE + cid * 8 + 1);
        poke(SMP_CORE_TABLE + cid * 8 + 1, jobs + 1);
        poke(SMP_CORE_TABLE + cid * 8 + 2, 0);
        g_ap_pid = 0;
        g_ap_rq_slot = -1;
        g_ap_ctx = -1;
        smp_mark_core_state(cid, SMP_CORE_IDLE);
    }
}

static int smp_enqueue_ex(int kind, int target, int arg0, int arg1, int prio, int res_mask,
                          int meta10, int ctx_idx, const char *name, int *out_pid) {
    vmm_map_win(SHRAM_WIN, TILE_SHRAM, 0);
    res_lock();
    int slot = -1, i;
    for (i = 0; i < SMP_RQ_SLOTS; i++) {
        int st = peek(SMP_RQ_BASE + i * 16 + 0);
        if (st == SMP_TASK_FREE) { slot = i; break; }
    }
    if (slot < 0) { res_unlock(); return -1; }

    int pid = peek(SMP_NEXT_PID);
    poke(SMP_NEXT_PID, pid + 1);

    int service = 0;
    if (ctx_idx >= 0 && ctx_idx < SMP_CTX_SLOTS && g_hw.shram_words >= 0x140000) {
        int cb = SMP_CTX_BASE + ctx_idx * SMP_CTX_WORDS;
        poke(cb + 1, pid);
        meta10 |= (peek(cb + 7) & 3) << 24;
        service = peek(cb + SMP_CTX_SERVICE);
        if (service && (peek(SMP_SERVICE_STOPPING) & (1 << (service - 1)))) {
            res_unlock(); return -1;
        }
        if (service) prio = peek(cb + SMP_CTX_PRIORITY);
    }

    int base = SMP_RQ_BASE + slot * 16;
    poke(SMP_PARENTS + slot, hw_core_id() ? smp_cur_pid() : g_cur_pid);
    poke(base + 1, pid);
    poke(base + 2, kind);
    poke(base + 3, target);
    poke(base + 4, arg0);
    poke(base + 5, arg1);
    poke(base + 6, 0);
    poke(base + 7, -1);
    poke(base + 8, 0);
    poke(base + 9, (prio & 3) | ((res_mask & 255) << 4) | (service << SMP_RQ_SERVICE_SHIFT));
    poke(base + 10, meta10);
    int k;
    for (k = 0; k < 5; k++) {
        int ch = (name && name[k]) ? name[k] : 0;
        poke(base + 11 + k, ch);
        if (!ch) {
            for (k = k + 1; k < 5; k++) poke(base + 11 + k, 0);
            break;
        }
    }
    poke(base + 0, SMP_TASK_READY);
    res_unlock();
    if (out_pid) *out_pid = pid;
    return slot;
}

static int smp_enqueue(int kind, int target, int arg0, int arg1, int prio, int res_mask, const char *name) {
    return smp_enqueue_ex(kind, target, arg0, arg1, prio, res_mask, 0, -1, name, (int *)0);
}

int smp_spawn_fn_ex(int fn_entry, int arg0, int arg1, int prio, int res_mask, const char *name) {
    return smp_enqueue(SMP_KIND_FN, fn_entry, arg0, arg1, prio, res_mask, name);
}

int smp_spawn_user_fn(int fn_entry, int arg0, int user_sh_off, int prio, int res_mask, const char *name) {
    return smp_enqueue(SMP_KIND_USER_FN, fn_entry, arg0, user_sh_off, prio, res_mask, name);
}

int smp_spawn_fn(int fn_entry, int arg0, int arg1, const char *name) {
    return smp_enqueue(SMP_KIND_FN, fn_entry, arg0, arg1, 1, 0, name);
}

static int g_smp_stage_next;

int smp_spawn_mex2_ex(int entry, int sh_off, int slot, int ctx_idx, const char *name, int *out_pid) {
    int cidx = (ctx_idx >= 0 && ctx_idx < SMP_CTX_SLOTS) ? ctx_idx : 0xFFFF;
    int arg1 = ((cidx & 0xFFFF) << 16) | (slot & 0xFFFF);
    return smp_enqueue_ex(SMP_KIND_MEX2, entry, sh_off, arg1, 1, 0, slot & 0xFFFF,
                          (cidx == 0xFFFF) ? -1 : cidx, name, out_pid);
}

int smp_spawn_mex2(int entry, int sh_off, int slot, const char *name) {
    return smp_spawn_mex2_ex(entry, sh_off, slot, 0xFFFF, name, (int *)0);
}

int smp_spawn_mexe(int ino, int mfs_size, const char *name) {
    if (ino <= 0 || mfs_size < MEXE_HDR_WORDS || mfs_size > 512) return -1;
    /* Stage MEXE image in SHRAM Bank 0 [0x10400..0x107FF] (2 * 512w slots) */
    int sidx = g_smp_stage_next & 1;
    g_smp_stage_next++;
    int stage_addr = SHRAM_BASE + 0x0400 + sidx * 512;
    int off = 0, buf[64];
    vmm_map_win(SHRAM_WIN, TILE_SHRAM, 0);
    while (off < mfs_size) {
        int got = mfs_read_at(ino, off, buf, 64);
        if (got <= 0) break;
        int i;
        for (i = 0; i < got; i++) poke(stage_addr + off + i, buf[i]);
        off += got;
    }
    return smp_enqueue(SMP_KIND_MEXE, 0, stage_addr, mfs_size, 1, 0, name);
}

int smp_wait_slot(int slot, int *out_rc, int *out_cid) {
    if (slot < 0 || slot >= SMP_RQ_SLOTS) return -1;
    int base = SMP_RQ_BASE + slot * 16;
    while (peek(base + 0) != SMP_TASK_DONE) {}
    if (out_rc)  *out_rc  = peek(base + 6);
    if (out_cid) *out_cid = peek(base + 7);
    return 0;
}

void smp_shutdown_all(void) {
    vmm_map_win(SHRAM_WIN, TILE_SHRAM, 0);
    poke(SMP_SHUTDOWN, 1);
    poke(SHRAM_BASE + 0x8000, 0xDEAD);
}
