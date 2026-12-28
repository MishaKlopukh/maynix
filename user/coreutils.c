/* ============================================================================
 * MAYNIX System Utilities & /bin Installer (user/coreutils.c)
 *   Diagnostic & kernel-interface utilities + /bin/* MEXT registration.
 *   All standard Unix file/text/toolchain utilities live in user/bins.c & vi.c.
 * ============================================================================ */

#include "coreutils.h"
#include "bins.h"
#include "wm.h"
#include "../include/maynix/hw.h"
#include "../include/libc/unistd.h"
#include "../include/libc/string.h"
#include "../kernel/kmem.h"
#include "../kernel/vmm.h"
#include "../kernel/res.h"
#include "../kernel/fs.h"
#include "../kernel/io.h"
#include "../kernel/proc.h"
#include "../kernel/syscall.h"
#include "../drivers/dma.h"
#include "../drivers/math_hw.h"
#include "../drivers/fb.h"
#include "../drivers/smp.h"
#include "../toolchain/dis.h"

int g_mx_a;
int g_mx_b;
int g_mx_last;
int g_mx_interleaves;

void mx_task_alpha(void) {
    int i, d;
    for (i = 0; i < 30; i++) {
        g_mx_a++;
        if (g_mx_last == 2) g_mx_interleaves++;
        g_mx_last = 1;
        for (d = 0; d < 25; d++) {}
    }
}

void mx_task_beta(void) {
    int i, d;
    for (i = 0; i < 30; i++) {
        g_mx_b++;
        if (g_mx_last == 1) g_mx_interleaves++;
        g_mx_last = 2;
        for (d = 0; d < 25; d++) {}
    }
}

int cmd_preempt(void) {
    g_mx_a = 0; g_mx_b = 0; g_mx_last = 0; g_mx_interleaves = 0;
    proc_init();
    proc_spawn("alpha", fn_addr(mx_task_alpha));
    proc_spawn("beta",  fn_addr(mx_task_beta));
    proc_run_preempt(400);
    k_puts("preempt: A="); k_putint(g_mx_a);
    k_puts(" B="); k_putint(g_mx_b);
    k_puts(" interleaves="); k_putint(g_mx_interleaves);
    k_puts(" switches="); k_putint(g_sched_switches);
    k_puts(" irqs="); k_putint(g_sched_irqs);
    k_putc('\n');
    return 0;
}

int cmd_cat(const char *path) {
    int ino = mfs_resolve(g_cwd, path);
    if (ino < 0 || g_inodes[ino].type == FT_DIR) return 1;
    int off = 0, sz = g_inodes[ino].size;
    char buf[64];
    while (off < sz) {
        int got = mfs_read_bytes(ino, off, buf, 64);
        if (got <= 0) break;
        int i;
        for (i = 0; i < got; i++) k_putc(buf[i]);
        off += got;
    }
    return 0;
}

int cmd_ps(void) {
    int i;
    k_puts("PID  CORE  PRI  RES  STATE   RC    TICKS   NAME\n");
    k_puts("  0     0    2    0  RUN     0     "); k_putint(proc_get_ticks(0)); k_puts("      init\n");
    k_puts("  1     0    1    0  RUN     0     "); k_putint(hw_cycles() >> 10); k_puts("      sh\n");
    if (wm_is_running()) {
        k_puts("  2     0    1    0  RUN     0     "); k_putint(hw_cycles() >> 10); k_puts("      wm\n");
    }
    for (i = 0; i < g_mex2_depth; i++) {
        if (g_mex2_pid[i] > 0) {
            k_puts(" "); k_putint(g_mex2_pid[i]); k_puts("     0    1    0  ");
            k_puts((i == g_mex2_depth - 1) ? "RUN     " : "SLEEP   ");
            k_puts("0     "); k_putint(hw_cycles() >> 10); k_puts("      ");
            k_puts(&g_mex2_name[i * 16]); k_putc('\n');
        }
    }
    int max_p = (g_proc_high_pid > 0) ? g_proc_high_pid : 3;
    if (max_p >= proc_max()) max_p = proc_max() - 1;
    for (i = 1; i <= max_p; i++) {
        char pname[16];
        proc_get_name(i, pname);
        if (pname[0] != 0) {
            k_puts("  "); k_putint(i + 1); k_puts("     0    ");
            k_putint(proc_get_prio(i)); k_puts("    0  ");
            k_puts(proc_get_state(i) ? "READY   " : "DONE    ");
            k_puts("0     ");
            k_putint(proc_get_ticks(i)); k_puts("      ");
            k_puts(pname); k_putc('\n');
        }
    }
    for (i = 0; i < SMP_RQ_SLOTS; i++) {
        int base = SMP_RQ_BASE + i * 16;
        int st = peek(base + 0);
        if (st == SMP_TASK_FREE) continue;
        int pr_res = peek(base + 9);
        k_puts(" "); k_putint(peek(base + 1)); k_puts("     ");
        k_putint(peek(base + 7)); k_puts("    ");
        k_putint(pr_res & 3); k_puts("    ");
        k_putint((pr_res >> 4) & 255); k_puts("  ");
        if (st == SMP_TASK_READY) k_puts("READY   ");
        else if (st == SMP_TASK_RUNNING) k_puts("RUN     ");
        else k_puts("DONE    ");
        k_putint(peek(base + 6)); k_puts("    ");
        k_putint(peek(base + 8)); k_puts("   ");
        int k;
        for (k = 0; k < 5; k++) {
            int ch = peek(base + 11 + k);
            if (!ch) break;
            k_putc(ch);
        }
        k_putc('\n');
    }
    return 0;
}

int cmd_df(void) {
    int inos = 0, i;
    for (i = 0; i < MFS_MAX_INODES; i++) if (g_inodes[i].used) inos++;
    k_puts(g_mfs_disk_mode ? "MFS3 (Block Disk + 96b LRU cache): " : "MFS3 (96b SHRAM ramdisk): ");
    k_puts("inodes="); k_putint(inos); k_putc('/'); k_putint(MFS_MAX_INODES);
    k_puts(" blocks="); k_putint(g_mfs_used_blks); k_putc('/'); k_putint(g_mfs_total_blks);
    k_puts(" ("); k_putint(g_mfs_total_blks * 256 / 1024); k_puts("Kw)\n");
    return 0;
}

int cmd_free(void) {
    int u, f, b;
    kmem_stats(&u, &f, &b);
    int free_banks = 0, i;
    for (i = VMM_USER_FIRST; i < VMM_NUM_BANKS; i++) if (g_bank_owner[i] == 0) free_banks++;
    k_puts("kmem: used="); k_putint(u); k_puts("w free="); k_putint(f);
    k_puts("w | user_banks="); k_putint(free_banks); k_putc('/');
    k_putint(VMM_NUM_BANKS - VMM_USER_FIRST); k_puts(" (");
    k_putint(free_banks * 4); k_puts("Kw)\n");
    return 0;
}

int cmd_lsmem(void) {
    int i;
    k_puts("WIN  TILE  OFFSET  PINNED\n");
    for (i = 0; i < VMM_NUM_WINS; i++) {
        k_puts("  "); k_putint(i); k_puts("  ");
        k_putint(g_win_tile[i]); k_puts("   ");
        k_putint(g_win_off[i]); k_puts("     ");
        k_puts(g_win_pinned[i] ? "YES\n" : "NO\n");
    }
    k_puts("BANKS (16x4Kw): ");
    for (i = 0; i < VMM_NUM_BANKS; i++) {
        if (g_bank_owner[i] == -2) k_putc('K');
        else if (g_bank_owner[i] == -1) k_putc('F');
        else if (g_bank_owner[i] == 0) k_putc('.');
        else k_putc('U');
    }
    k_puts(" (K=kern F=mfs .=free U=user)\n");
    return 0;
}

int cmd_lstiles(void) {
    k_puts("TILES (mask="); k_putint(g_boot_tiles); k_puts("): ");
    if (g_boot_tiles & 1)   k_puts("SHRAM ");
    if (g_boot_tiles & 2)   k_puts("BLK ");
    if (g_boot_tiles & 4)   k_puts("DMA ");
    if (g_boot_tiles & 8)   k_puts("DIV ");
    if (g_boot_tiles & 16)  k_puts("FPU ");
    if (g_boot_tiles & 32)  k_puts("FB ");
    if (g_boot_tiles & 64)  k_puts("PS2 ");
    if (g_boot_tiles & 128) k_puts("CCTRL");
    k_putc('\n');
    return 0;
}

int cmd_dmesg(void) {
    k_puts("MAYNIX 1.0 boot_stage="); k_putint(g_boot_stage);
    k_puts(" arch="); k_puts(hw_is_64bit() ? "64" : "32");
    k_puts(" smp="); k_putint(hw_core_count());
    k_puts(" tiles="); k_putint(g_boot_tiles);
    k_puts(" mfs_lba="); k_putint(g_boot_mfs_lba);
    k_puts(" boot_cyc="); k_putint(g_boot_cycles);
    k_putc('\n');
    return 0;
}

int cmd_uname(void) {
    k_puts("MAYNIX 1.0 ");
    k_puts(hw_is_64bit() ? "mayn64" : "mayn32");
    k_puts(" smp="); k_putint(hw_core_count());
    k_puts(" stage="); k_putint(g_boot_stage);
    k_putc('\n');
    return 0;
}

int cmd_cores(void) {
    int nc = hw_core_count();
    int c;
    k_puts("CORE  ROLE  STATE      JOBS\n");
    for (c = 0; c < nc; c++) {
        int st = smp_core_state(c);
        k_puts("   "); k_putint(c); k_puts("  ");
        k_puts(c == 0 ? "BSP   " : "AP    ");
        if (st == SMP_CORE_BSP)            k_puts("RUNNING    ");
        else if (st == SMP_CORE_IDLE)      k_puts("IDLE       ");
        else if (st == SMP_CORE_RUN)       k_puts("RUNNING    ");
        else if (st == SMP_CORE_TOOLCHAIN) k_puts("TOOLCHAIN  ");
        else if (st == SMP_CORE_HALTED)    k_puts("HALTED     ");
        else                               k_puts("OFFLINE    ");
        k_putint(smp_core_jobs(c));
        k_putc('\n');
    }
    return 0;
}

int cmd_hwbench(void) {
    int t0, t1;
    int b1 = vmm_bank_alloc(1);
    int b2 = vmm_bank_alloc(1);
    if (b1 < 0 || b2 < 0) {
        if (b1 >= 0) vmm_bank_free(b1);
        if (b2 >= 0) vmm_bank_free(b2);
        k_puts("DMA bank-copy (64w): SKIP (insufficient user banks)\n");
    } else {
    t0 = hw_cycles();
    drv_dma_fill(vmm_bank_sh_off(b1), 64, 0xCAFE);
    drv_dma_bank_copy(b1, b2, 64);
    t1 = hw_cycles();
    int p2 = vmm_map_user_bank(0, b2);
    int dma_ok = (peek(p2) == 0xCAFE && peek(p2 + 63) == 0xCAFE);
    vmm_bank_free(b1);
    vmm_bank_free(b2);
    k_puts("DMA bank-copy (64w): "); k_puts(dma_ok ? "OK" : "FAIL");
    k_puts(" ("); k_putint(t1 - t0); k_puts(" cyc)\n");
    }

    t0 = hw_cycles();
    int q = drv_sdiv(1000, 23);
    int r = drv_smod(1000, 23);
    t1 = hw_cycles();
    k_puts("DIV (1000/23): q="); k_putint(q); k_puts(" r="); k_putint(r);
    k_puts(" ("); k_putint(t1 - t0); k_puts(" cyc)\n");

    t0 = hw_cycles();
    int fa = drv_fpu_itof(10), fb = drv_fpu_itof(4), fc = drv_fpu_itof(6), fd = drv_fpu_itof(2);
    int fres = drv_fpu_ftoi(drv_fpu_div(drv_fpu_mul(drv_fpu_add(fa, fb), fc), fd));
    t1 = hw_cycles();
    k_puts("FPU ((10+4)*6/2): "); k_putint(fres);
    k_puts(" ("); k_putint(t1 - t0); k_puts(" cyc)\n");
    return 0;
}

static int smp_bench_sq(void) {
    int x = smp_cur_arg0();
    return x * x;
}

int cmd_smpbench(void) {
    int t0 = hw_cycles();
    int slots[6], j;
    for (j = 0; j < 6; j++) {
        slots[j] = smp_spawn_fn(fn_addr(smp_bench_sq), j + 1, 0, "sq");
    }
    int sum = 0, cmask = 0;
    for (j = 0; j < 6; j++) {
        int rc = 0, cid = 0;
        smp_wait_slot(slots[j], &rc, &cid);
        sum += rc;
        if (cid >= 0 && cid < 16) cmask |= (1 << cid);
    }
    int t1 = hw_cycles();
    k_puts("SMP parallel tasks (6 C jobs): sum="); k_putint(sum);
    k_puts(" core_mask="); k_putint(cmask);
    k_puts(" ("); k_putint(t1 - t0); k_puts(" cyc)\n");
    return 0;
}

void gui_draw_num(int x, int y, int n, int fg, int bg) {
    char buf[16];
    int i = 0;
    if (n == 0) { drv_fb_char(x, y, '0', fg, bg); return; }
    if (n < 0) { drv_fb_char(x, y, '-', fg, bg); x += 8; n = -n; }
    while (n > 0 && i < 15) { buf[i++] = '0' + (n % 10); n = n / 10; }
    while (i > 0) { drv_fb_char(x, y, buf[--i], fg, bg); x += 8; }
}

static int smp_res_worker(void) {
    int n = smp_cur_arg0();
    int d = smp_cur_div();
    int f = smp_cur_fpu();
    /* Use our provisioned dedicated hardware DIV tile (TILE_DIV + d) directly! */
    int tile_div = TILE_DIV + (d >= 0 ? d : 0);
    vmm_map_win(SCRATCH_WIN, tile_div, 0);
    poke(SCRATCH_BASE + 0, n * 100);
    poke(SCRATCH_BASE + 1, 7);
    poke(SCRATCH_BASE + 2, 1);
    while (peek(SCRATCH_BASE + 3) != 0) {}
    int q = peek(SCRATCH_BASE + 4);
    return q + (f >= 0 ? 1 : 0);
}

int cmd_schedtest(void) {
    int t0 = hw_cycles();
    int slots[6], j;
    for (j = 0; j < 6; j++) {
        int prio = (j < 2) ? 0 : ((j < 4) ? 1 : 2);
        int rmask = (g_hw.n_fpus > 0 ? RES_FPU : 0) | (g_hw.n_divs > 0 ? RES_DIV : 0);
        slots[j] = smp_spawn_fn_ex(fn_addr(smp_res_worker), j + 1, 0, prio, rmask, "rjob");
    }
    int sum = 0, cmask = 0;
    for (j = 0; j < 6; j++) {
        int rc = 0, cid = 0;
        smp_wait_slot(slots[j], &rc, &cid);
        sum += rc;
        if (cid >= 0 && cid < 16) cmask |= (1 << cid);
    }
    int t1 = hw_cycles();
    k_puts("schedtest (6 prio+DIV+FPU jobs): sum="); k_putint(sum);
    k_puts(" core_mask="); k_putint(cmask);
    k_puts(" leaked="); k_putint(res_count_busy(R_KIND_DIV) + res_count_busy(R_KIND_FPU));
    k_puts(" ("); k_putint(t1 - t0); k_puts(" cyc)\n");
    return 0;
}

static int bin_schedtest_main(void) { return cmd_schedtest(); }

static int bin_uname_main(void)    { return cmd_uname(); }
static int bin_dmesg_main(void)    { return cmd_dmesg(); }
static int bin_free_main(void)     { return cmd_free(); }
static int bin_df_main(void)       { return cmd_df(); }
static int bin_lsmem_main(void)    { return cmd_lsmem(); }
static int bin_lstiles_main(void)  { return cmd_lstiles(); }
static int bin_ps_main(void)       { return cmd_ps(); }
static int bin_preempt_main(void)  { return cmd_preempt(); }
static int bin_cores_main(void)    { return cmd_cores(); }
static int bin_hwbench_main(void)  { return cmd_hwbench(); }
static int bin_smpbench_main(void) { return cmd_smpbench(); }
static int bin_dis_main(void) {
    if (u_argc() < 2) { k_puts("usage: dis <bin>\n"); return 1; }
    return cmd_dis(u_argv(1));
}
static int bin_wm_main(void) {
    return cmd_wm(u_argc() >= 2 && k_strcmp(u_argv(1), "-i") == 0);
}

void user_install_bins(void) {
    mfs_install_bin("ls",       fn_addr(bin_ls_main));
    mfs_install_bin("cat",      fn_addr(bin_cat_main));
    mfs_install_bin("wc",       fn_addr(bin_wc_main));
    mfs_install_bin("grep",     fn_addr(bin_grep_main));
    mfs_install_bin("head",     fn_addr(bin_head_main));
    mfs_install_bin("tail",     fn_addr(bin_tail_main));
    mfs_install_bin("cp",       fn_addr(bin_cp_main));
    mfs_install_bin("mv",       fn_addr(bin_mv_main));
    mfs_install_bin("rm",       fn_addr(bin_rm_main));
    mfs_install_bin("mkdir",    fn_addr(bin_mkdir_main));
    mfs_install_bin("touch",    fn_addr(bin_touch_main));
    mfs_install_bin("stat",     fn_addr(bin_stat_main));
    mfs_install_bin("hexdump",  fn_addr(bin_hexdump_main));
    mfs_install_bin("diff",     fn_addr(bin_diff_main));
    mfs_install_bin("sort",     fn_addr(bin_sort_main));
    mfs_install_bin("uniq",     fn_addr(bin_uniq_main));
    mfs_install_bin("echo",     fn_addr(bin_echo_main));
    mfs_install_bin("vi",       fn_addr(bin_vi_main));
    mfs_install_bin("man",      fn_addr(bin_man_main));
    mfs_install_bin("lshw",     fn_addr(bin_lshw_main));
    mfs_install_bin("uname",    fn_addr(bin_uname_main));
    mfs_install_bin("dmesg",    fn_addr(bin_dmesg_main));
    mfs_install_bin("free",     fn_addr(bin_free_main));
    mfs_install_bin("df",       fn_addr(bin_df_main));
    mfs_install_bin("lsmem",    fn_addr(bin_lsmem_main));
    mfs_install_bin("lstiles",  fn_addr(bin_lstiles_main));
    mfs_install_bin("ps",       fn_addr(bin_ps_main));
    mfs_install_bin("preempt",  fn_addr(bin_preempt_main));
    mfs_install_bin("cores",    fn_addr(bin_cores_main));
    mfs_install_bin("hwbench",  fn_addr(bin_hwbench_main));
    mfs_install_bin("smpbench", fn_addr(bin_smpbench_main));
    mfs_install_bin("schedtest",fn_addr(bin_schedtest_main));
    mfs_install_bin("dis",      fn_addr(bin_dis_main));
    mfs_install_bin("gui",      fn_addr(bin_wm_main));
    mfs_install_bin("wm",       fn_addr(bin_wm_main));
}
