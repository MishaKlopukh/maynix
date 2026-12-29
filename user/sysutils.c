/* ============================================================================
 * MAYNIX Standalone Userspace System Utilities & Benchmarks (user/sysutils.c)
 *   Compiled per-command via `-DCMD_<NAME>` into individual standalone
 *   `/bin/<name>` MEX2 executables — ZERO kernel footprint!
 * ============================================================================ */

#include "../include/libc/stdio.h"
#include "../include/libc/unistd.h"
#include "../include/libc/string.h"
#include "../include/maynix/hwinfo.h"

#ifdef CMD_UNAME
int main(void) {
    hwinfo_t hw;
    if (hwinfo(&hw) < 0) return 1;
    u_puts("MAYNIX 1.0 ");
    u_puts((hw.arch_bits == 64) ? "mayn64" : "mayn32");
    u_puts(" smp="); u_putint(hw.n_cores);
    u_puts(" stage="); u_putint(hw.boot_stage);
    u_putc('\n');
    return 0;
}
#endif

#ifdef CMD_DMESG
int main(void) {
    hwinfo_t hw;
    if (hwinfo(&hw) < 0) return 1;
    u_puts("MAYNIX 1.0 boot_stage="); u_putint(hw.boot_stage);
    u_puts(" arch="); u_puts((hw.arch_bits == 64) ? "64" : "32");
    u_puts(" smp="); u_putint(hw.n_cores);
    u_puts(" tiles="); u_putint(hw.boot_tiles);
    u_puts(" mfs_lba="); u_putint(hw.boot_mfs_lba);
    u_puts(" boot_cyc="); u_putint(hw.boot_cycles);
    u_putc('\n');
    return 0;
}
#endif

#ifdef CMD_DF
int main(void) {
    hwinfo_t hw;
    if (hwinfo(&hw) < 0) return 1;
    u_puts(hw.mfs_disk_mode ? "MFS3 (Block Disk + 96b LRU cache): " : "MFS3 (96b SHRAM ramdisk): ");
    u_puts("inodes="); u_putint(hw.mfs_used_inodes); u_putc('/'); u_putint(hw.mfs_max_inodes);
    u_puts(" blocks="); u_putint(hw.mfs_used_blks); u_putc('/'); u_putint(hw.mfs_total_blks);
    u_puts(" ("); u_putint(hw.mfs_total_blks * 256 / 1024); u_puts("Kw)\n");
    return 0;
}
#endif

#ifdef CMD_FREE
int main(void) {
    hwinfo_t hw;
    if (hwinfo(&hw) < 0) return 1;
    u_puts("user_banks="); u_putint(hw.user_banks_free); u_putc('/');
    u_putint(hw.user_banks_total); u_puts(" (");
    u_putint(hw.user_banks_free * (hw.user_bank_words >> 10)); u_puts("Kw free, ");
    u_putint(hw.user_bank_words >> 10); u_puts("Kw/bank)\n");
    return 0;
}
#endif

#ifdef CMD_LSTILES
int main(void) {
    hwinfo_t hw;
    if (hwinfo(&hw) < 0) return 1;
    int t = hw.boot_tiles;
    u_puts("TILES (mask="); u_putint(t); u_puts("): ");
    if (t & 1)   u_puts("SHRAM ");
    if (t & 2)   u_puts("BLK ");
    if (t & 4)   u_puts("DMA ");
    if (t & 8)   u_puts("DIV ");
    if (t & 16)  u_puts("FPU ");
    if (t & 32)  u_puts("FB ");
    if (t & 64)  u_puts("PS2 ");
    if (t & 128) u_puts("CCTRL");
    u_putc('\n');
    return 0;
}
#endif

#ifdef CMD_LSMEM
int main(void) {
    meminfo_t mi;
    if (kstat(KSTAT_MEM_INFO, (int)&mi, 0) < 0) return 1;
    int i;
    u_puts("WIN  TILE  OFFSET  PINNED\n");
    for (i = 0; i < 8; i++) {
        u_puts("  "); u_putint(i); u_puts("  ");
        u_putint(mi.win_tile[i]); u_puts("   ");
        u_putint(mi.win_off[i]); u_puts("     ");
        u_puts(mi.win_pinned[i] ? "YES\n" : "NO\n");
    }
    u_puts("BANKS ("); u_putint(mi.num_banks); u_putc('x');
    u_putint(mi.bank_words >> 10); u_puts("Kw): ");
    for (i = 0; i < mi.num_banks && i < 64; i++) {
        int o = mi.bank_owner[i];
        if (o == -2) u_putc('K');
        else if (o == -1) u_putc('F');
        else if (o == 0) u_putc('.');
        else u_putc('U');
    }
    u_puts(" (K=kern F=mfs .=free U=user)\n");
    return 0;
}
#endif

#ifdef CMD_CORES
int main(void) {
    hwinfo_t hw;
    if (hwinfo(&hw) < 0) return 1;
    int nc = hw.n_cores, c;
    u_puts("CORE  ROLE  STATE      JOBS\n");
    for (c = 0; c < nc; c++) {
        int ci[2];
        ci[0] = 0; ci[1] = 0;
        kstat(KSTAT_CORE_INFO, c, (int)ci);
        int st = ci[0];
        u_puts("   "); u_putint(c); u_puts("  ");
        u_puts(c == 0 ? "BSP   " : "AP    ");
        if (st == 1)      u_puts("RUNNING    ");
        else if (st == 2) u_puts("IDLE       ");
        else if (st == 3) u_puts("RUNNING    ");
        else if (st == 5) u_puts("HALTED     ");
        else              u_puts("OFFLINE    ");
        u_putint(ci[1]);
        u_putc('\n');
    }
    return 0;
}
#endif

#ifdef CMD_PS
int main(void) {
    procinfo_t pi;
    int idx = 0;
    u_puts("PID  CORE  PRI  RES  STATE   RC    TICKS   NAME\n");
    while (proc_info(idx, &pi) == 0) {
        u_puts("  "); u_putint(pi.pid); u_puts("     ");
        u_putint(pi.core); u_puts("    ");
        u_putint(pi.prio); u_puts("    ");
        u_putint(pi.res); u_puts("  ");
        if (pi.state == 1)      u_puts("READY   ");
        else if (pi.state == 2) u_puts("RUN     ");
        else                    u_puts("DONE    ");
        u_putint(pi.rc); u_puts("     ");
        u_putint(pi.ticks); u_puts("      ");
        u_puts(pi.name); u_putc('\n');
        idx++;
    }
    return 0;
}
#endif

#ifdef CMD_HWBENCH
int main(void) {
    int t0, t1;
    int b1 = bank_alloc();
    int b2 = bank_alloc();
    if (b1 < 0 || b2 < 0) {
        if (b1 >= 0) bank_free(b1);
        if (b2 >= 0) bank_free(b2);
        u_puts("DMA bank-copy (64w): SKIP (insufficient user banks)\n");
    } else {
        t0 = u_ticks();
        dma_bank_fill(b1, 64, 0xCAFE);
        dma_bank_copy(b1, b2, 64);
        t1 = u_ticks();
        /* ALWAYS map into slot 1 (USER_WIN_B) — slot 0 holds our own code! */
        int p2 = bank_map(1, b2);
        int dma_ok = (p2 != 0 && *(int *)(p2) == 0xCAFE && *(int *)(p2 + 63) == 0xCAFE);
        bank_free(b1);
        bank_free(b2);
        u_puts("DMA bank-copy (64w): "); u_puts(dma_ok ? "OK" : "FAIL");
        u_puts(" ("); u_putint(t1 - t0); u_puts(" cyc)\n");
    }

    t0 = u_ticks();
    int q = u_sdiv(1000, 23);
    int r = u_smod(1000, 23);
    t1 = u_ticks();
    u_puts("DIV (1000/23): q="); u_putint(q); u_puts(" r="); u_putint(r);
    u_puts(" ("); u_putint(t1 - t0); u_puts(" cyc)\n");

    t0 = u_ticks();
    int fa = fpu_op(FPU_OP_ITOF, 10, 0);
    int fb = fpu_op(FPU_OP_ITOF, 4, 0);
    int fc = fpu_op(FPU_OP_ITOF, 6, 0);
    int fd = fpu_op(FPU_OP_ITOF, 2, 0);
    int fres = fpu_op(FPU_OP_FTOI,
                      fpu_op(FPU_OP_DIV,
                             fpu_op(FPU_OP_MUL, fpu_op(FPU_OP_ADD, fa, fb), fc),
                             fd),
                      0);
    t1 = u_ticks();
    u_puts("FPU ((10+4)*6/2): "); u_putint(fres);
    u_puts(" ("); u_putint(t1 - t0); u_puts(" cyc)\n");
    return 0;
}
#endif

#ifdef CMD_PREEMPT
static int g_mx_a;
static int g_mx_b;
static int g_mx_last;
static int g_mx_interleaves;

static void mx_task_alpha(void) {
    int i, d;
    for (i = 0; i < 30; i++) {
        g_mx_a++;
        if (g_mx_last == 2) g_mx_interleaves++;
        g_mx_last = 1;
        for (d = 0; d < 25; d++) {}
    }
}

static void mx_task_beta(void) {
    int i, d;
    for (i = 0; i < 30; i++) {
        g_mx_b++;
        if (g_mx_last == 1) g_mx_interleaves++;
        g_mx_last = 2;
        for (d = 0; d < 25; d++) {}
    }
}

int main(void) {
    g_mx_a = 0; g_mx_b = 0; g_mx_last = 0; g_mx_interleaves = 0;
    thread_spawn("alpha", (int)mx_task_alpha);
    thread_spawn("beta",  (int)mx_task_beta);
    int stats[2];
    stats[0] = 0; stats[1] = 0;
    thread_run(400, stats);
    u_puts("preempt: A="); u_putint(g_mx_a);
    u_puts(" B="); u_putint(g_mx_b);
    u_puts(" interleaves="); u_putint(g_mx_interleaves);
    u_puts(" switches="); u_putint(stats[0]);
    u_puts(" irqs="); u_putint(stats[1]);
    u_putc('\n');
    return 0;
}
#endif

#ifdef CMD_SMPBENCH
static int smp_bench_sq(int x, int d, int f, int xa) {
    (void)d; (void)f; (void)xa;
    return x * x;
}

int main(void) {
    int t0 = u_ticks();
    int slots[6], j;
    smp_job_req_t req;
    req.fn_addr = (int)smp_bench_sq;
    req.prio = 1;
    req.res_mask = 0;
    req.name[0] = 's'; req.name[1] = 'q'; req.name[2] = 0;
    for (j = 0; j < 6; j++) {
        req.arg0 = j + 1;
        slots[j] = smp_job_spawn(&req);
    }
    int sum = 0, cmask = 0;
    for (j = 0; j < 6; j++) {
        int out[2];
        out[0] = 0; out[1] = 0;
        smp_job_wait(slots[j], out);
        sum += out[0];
        if (out[1] >= 0 && out[1] < 16) cmask |= (1 << out[1]);
    }
    int t1 = u_ticks();
    u_puts("SMP parallel tasks (6 C jobs): sum="); u_putint(sum);
    u_puts(" core_mask="); u_putint(cmask);
    u_puts(" ("); u_putint(t1 - t0); u_puts(" cyc)\n");
    return 0;
}
#endif

#ifdef CMD_SCHEDTEST
#ifdef __MAYN64__
#define SCRATCH_BASE_U 0x3000000000000
#else
#define SCRATCH_BASE_U 0x300000
#endif

static int smp_res_worker(int n, int d, int f, int xa) {
    (void)xa;
    /* Use our provisioned dedicated hardware DIV tile (0x600 + d) on SCRATCH_WIN (2) */
    int tile_div = 0x600 + (d >= 0 ? d : 0);
    *(int *)0x0008 = 2;
    *(int *)0x0009 = tile_div;
    *(int *)0x000A = 0;
    *(int *)0x000B = 1;
    *(int *)(SCRATCH_BASE_U + 0) = n * 100;
    *(int *)(SCRATCH_BASE_U + 1) = 7;
    *(int *)(SCRATCH_BASE_U + 2) = 1;
    while (*(int *)(SCRATCH_BASE_U + 3) != 0) {}
    int q = *(int *)(SCRATCH_BASE_U + 4);
    return q + (f >= 0 ? 1 : 0);
}

int main(void) {
    hwinfo_t hw;
    if (hwinfo(&hw) < 0) return 1;
    int t0 = u_ticks();
    int slots[6], j;
    smp_job_req_t req;
    req.fn_addr = (int)smp_res_worker;
    req.res_mask = (hw.n_fpus > 0 ? RES_FPU : 0) | (hw.n_divs > 0 ? RES_DIV : 0);
    req.name[0] = 'r'; req.name[1] = 'j'; req.name[2] = 'o'; req.name[3] = 'b'; req.name[4] = 0;
    for (j = 0; j < 6; j++) {
        req.arg0 = j + 1;
        req.prio = (j < 2) ? 0 : ((j < 4) ? 1 : 2);
        slots[j] = smp_job_spawn(&req);
    }
    int sum = 0, cmask = 0;
    for (j = 0; j < 6; j++) {
        int out[2];
        out[0] = 0; out[1] = 0;
        smp_job_wait(slots[j], out);
        sum += out[0];
        if (out[1] >= 0 && out[1] < 16) cmask |= (1 << out[1]);
    }
    int t1 = u_ticks();
    hwinfo(&hw);
    u_puts("schedtest (6 prio+DIV+FPU jobs): sum="); u_putint(sum);
    u_puts(" core_mask="); u_putint(cmask);
    u_puts(" leaked="); u_putint(hw.busy_divs + hw.busy_fpus);
    u_puts(" ("); u_putint(t1 - t0); u_puts(" cyc)\n");
    return 0;
}
#endif
