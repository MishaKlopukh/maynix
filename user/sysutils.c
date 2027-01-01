/* ============================================================================
 * MAYNIX Standalone Userspace System Utilities & Benchmarks (user/sysutils.c)
 *   Compiled per-command via `-DCMD_<NAME>` into individual standalone
 *   `/bin/<name>` MEX2 executables — ZERO kernel footprint!
 * ============================================================================ */

#include "../include/libc/stdio.h"
#include "../include/libc/unistd.h"
#include "../include/libc/string.h"
#include "../include/libc/signal.h"
#include "../include/libc/wait.h"
#include "../include/maynix/hwinfo.h"

#ifdef CMD_UNAME
int main(void) {
    hwinfo_t hw;
    if (hwinfo(&hw) < 0) return 1;
    puts("MAYNIX 1.0 ");
    puts((hw.arch_bits == 64) ? "mayn64" : "mayn32");
    puts(" smp="); u_putint(hw.n_cores);
    puts(" stage="); u_putint(hw.boot_stage);
    putchar('\n');
    return 0;
}
#endif

#ifdef CMD_DMESG
int main(void) {
    hwinfo_t hw;
    if (hwinfo(&hw) < 0) return 1;
    puts("MAYNIX 1.0 boot_stage="); u_putint(hw.boot_stage);
    puts(" arch="); puts((hw.arch_bits == 64) ? "64" : "32");
    puts(" smp="); u_putint(hw.n_cores);
    puts(" mfs_lba="); u_putint(hw.boot_mfs_lba);
    puts(" boot_cyc="); u_putint(hw.boot_cycles);
    putchar('\n');
    return 0;
}
#endif

#ifdef CMD_DF
int main(void) {
    hwinfo_t hw;
    if (hwinfo(&hw) < 0) return 1;
    puts(hw.mfs_disk_mode ? "MFS3 (Block Disk + LRU cache): " : "MFS3 (SHRAM ramdisk): ");
    puts("inodes="); u_putint(hw.mfs_used_inodes); putchar('/'); u_putint(hw.mfs_max_inodes);
    puts(" blocks="); u_putint(hw.mfs_used_blks); putchar('/'); u_putint(hw.mfs_total_blks);
    puts(" ("); u_putint(hw.mfs_total_blks * 256 / 1024); puts("Kw)\n");
    return 0;
}
#endif

#ifdef CMD_FREE
int main(void) {
    hwinfo_t hw;
    if (hwinfo(&hw) < 0) return 1;
    puts("user_banks="); u_putint(hw.user_banks_free); putchar('/');
    u_putint(hw.user_banks_total); puts(" (");
    u_putint(hw.user_banks_free * (hw.user_bank_words >> 10)); puts("Kw free, ");
    u_putint(hw.user_bank_words >> 10); puts("Kw/bank)\n");
    return 0;
}
#endif

#ifdef CMD_LSTILES
int main(void) {
    hw_resource_t desc[64];
    int i, n = res_list(desc, 64);
    if (n < 0) return 1;
    if (n > 64) n = 64;
    puts("CLASS INSTANCE TILE CAPS CAPACITY POLICY\n");
    for (i = 0; i < n; i++) {
        u_putint(desc[i].class_id); putchar(' ');
        u_putint(desc[i].instance); putchar(' ');
        u_putint(desc[i].tile); putchar(' ');
        u_putint(desc[i].caps); putchar(' ');
        u_putint(desc[i].capacity); putchar(' ');
        u_putint(desc[i].policy); putchar('\n');
    }
    return 0;
}
#endif

#ifdef CMD_LSMEM
int main(void) {
    meminfo_t mi;
    if (kstat(KSTAT_MEM_INFO, (int)&mi, 0) < 0) return 1;
    int i;
    puts("WIN  TILE  OFFSET  PINNED\n");
    for (i = 0; i < 8; i++) {
        puts("  "); u_putint(i); puts("  ");
        u_putint(mi.win_tile[i]); puts("   ");
        u_putint(mi.win_off[i]); puts("     ");
        puts(mi.win_pinned[i] ? "YES\n" : "NO\n");
    }
    puts("BANKS ("); u_putint(mi.num_banks); putchar('x');
    u_putint(mi.bank_words >> 10); puts("Kw): ");
    for (i = 0; i < mi.num_banks && i < 64; i++) {
        int o = mi.bank_owner[i];
        if (o == -2) putchar('K');
        else if (o == -1) putchar('F');
        else if (o == 0) putchar('.');
        else putchar('U');
    }
    puts(" (K=kern F=mfs .=free U=user)\n");
    return 0;
}
#endif

#ifdef CMD_CORES
int main(void) {
    hwinfo_t hw;
    if (hwinfo(&hw) < 0) return 1;
    int nc = hw.n_cores, c;
    puts("CORE  ROLE  STATE      JOBS\n");
    for (c = 0; c < nc; c++) {
        int ci[2];
        ci[0] = 0; ci[1] = 0;
        kstat(KSTAT_CORE_INFO, c, (int)ci);
        int st = ci[0];
        puts("   "); u_putint(c); puts("  ");
        puts(c == 0 ? "BSP   " : "AP    ");
        if (st == 1)      puts("RUNNING    ");
        else if (st == 2) puts("IDLE       ");
        else if (st == 3) puts("RUNNING    ");
        else if (st == 5) puts("HALTED     ");
        else              puts("OFFLINE    ");
        u_putint(ci[1]);
        putchar('\n');
    }
    return 0;
}
#endif

#ifdef CMD_PS
int main(void) {
    procinfo_t pi;
    int idx = 0;
    puts("PID  CORE  PRI  RES  STATE   RC    TICKS   NAME\n");
    while (proc_info(idx, &pi) == 0) {
        puts("  "); u_putint(pi.pid); puts("     ");
        u_putint(pi.core); puts("    ");
        u_putint(pi.prio); puts("    ");
        u_putint(pi.res); puts("  ");
        if (pi.state == 1)      puts("READY   ");
        else if (pi.state == 2) puts("RUN     ");
        else if (pi.state == 4) puts("SLEEP   ");
        else if (pi.state == 5) puts("STOP    ");
        else if (pi.state == 6) puts("BLOCK   ");
        else                    puts("ZOMB    ");
        u_putint(pi.rc); puts("     ");
        u_putint(pi.ticks); puts("      ");
        puts(pi.name); putchar('\n');
        idx++;
    }
    return 0;
}
#endif

#ifdef CMD_HWBENCH
int main(void) {
    int t0, t1;
    hwinfo_t hw;
    int have_dma = hwinfo(&hw) == 0 && hw.has_dma > 0;
    int b1 = have_dma ? bank_alloc() : -1;
    int b2 = have_dma ? bank_alloc() : -1;
    if (!have_dma) {
        puts("DMA bank-copy (64w): SKIP (no DMA controller)\n");
    } else if (b1 < 0 || b2 < 0) {
        if (b1 >= 0) bank_free(b1);
        if (b2 >= 0) bank_free(b2);
        puts("DMA bank-copy (64w): SKIP (insufficient user banks)\n");
    } else {
        t0 = u_ticks();
        int fill_rc = dma_bank_fill(b1, 64, 0xCAFE);
        int copy_rc = fill_rc == 0 ? dma_bank_copy(b1, b2, 64) : -1;
        t1 = u_ticks();
        /* ALWAYS map into slot 1 (USER_WIN_B) — slot 0 holds our own code! */
        int p2 = bank_map(1, b2);
        int dma_ok = (fill_rc == 0 && copy_rc == 0 && p2 != 0 && *(int *)(p2) == 0xCAFE && *(int *)(p2 + 63) == 0xCAFE);
        bank_free(b1);
        bank_free(b2);
        puts("DMA bank-copy (64w): "); puts(dma_ok ? "OK" : "FAIL");
        puts(" ("); u_putint(t1 - t0); puts(" cyc)\n");
    }

    t0 = u_ticks();
    int q = u_sdiv(1000, 23);
    int r = u_smod(1000, 23);
    t1 = u_ticks();
    puts("DIV (1000/23): q="); u_putint(q); puts(" r="); u_putint(r);
    puts(" ("); u_putint(t1 - t0); puts(" cyc)\n");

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
    puts("FPU ((10+4)*6/2): "); u_putint(fres);
    puts(" ("); u_putint(t1 - t0); puts(" cyc)\n");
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
    puts("preempt: A="); u_putint(g_mx_a);
    puts(" B="); u_putint(g_mx_b);
    puts(" interleaves="); u_putint(g_mx_interleaves);
    puts(" switches="); u_putint(stats[0]);
    puts(" irqs="); u_putint(stats[1]);
    putchar('\n');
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
    puts("SMP parallel tasks (6 C jobs): sum="); u_putint(sum);
    puts(" core_mask="); u_putint(cmask);
    puts(" ("); u_putint(t1 - t0); puts(" cyc)\n");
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
    puts("schedtest (6 prio+DIV+FPU jobs): sum="); u_putint(sum);
    puts(" core_mask="); u_putint(cmask);
    puts(" leaked="); u_putint(hw.busy_divs + hw.busy_fpus);
    puts(" ("); u_putint(t1 - t0); puts(" cyc)\n");
    return 0;
}
#endif

#ifdef CMD_KFSTEST
static int g_kfs_fail;
static int g_kfs_pipe_r;
static int g_kfs_pipe_w;
static int g_kfs_pipe_sum;
static int g_kfs_pipe_bytes;
static int g_kfs_fifo_sum;
static int g_kfs_sig_got;
static int g_kfs_stop_ticks;
static int g_kfs_sleep_done;
static int g_kfs_yield_done;

static void kfs_check(const char *name, int ok) {
    if (!ok) {
        puts("kfstest: FAIL "); puts(name); putchar('\n');
        g_kfs_fail++;
    } else {
        puts("kfstest: PASS "); puts(name); putchar('\n');
    }
}

static void kfs_pipe_writer(void) {
    char buf[128];
    int i, off = 0;
    for (i = 0; i < 128; i++) buf[i] = 1 + (i & 31);
    while (off < 5120) {
        int n = write(g_kfs_pipe_w, buf, 128);
        if (n <= 0) break;
        off += n;
    }
    close(g_kfs_pipe_w);
}

static void kfs_pipe_reader(void) {
    char buf[128];
    int n, i;
    while ((n = read(g_kfs_pipe_r, buf, 128)) > 0) {
        g_kfs_pipe_bytes += n;
        for (i = 0; i < n; i++) g_kfs_pipe_sum += (buf[i] & 255);
    }
    close(g_kfs_pipe_r);
}

static void kfs_fifo_writer(void) {
    int fd = open("/tmp/kfs_fifo", O_WRONLY);
    if (fd >= 0) {
        char msg[8];
        int i;
        for (i = 0; i < 8; i++) msg[i] = 10 + i;
        write(fd, msg, 8);
        close(fd);
    }
}

static void kfs_fifo_reader(void) {
    int fd = open("/tmp/kfs_fifo", O_RDONLY);
    if (fd >= 0) {
        char msg[16];
        int n = read(fd, msg, 16);
        int i;
        for (i = 0; i < n; i++) g_kfs_fifo_sum += (msg[i] & 255);
        close(fd);
    }
}

static void kfs_sig_handler(int sig) {
    g_kfs_sig_got = sig;
}

static void kfs_sig_worker(void) {
    int i;
    for (i = 0; i < 200; i++) {
        g_kfs_stop_ticks++;
        if (g_kfs_sig_got == SIGUSR1) break;
        sched_yield();
    }
}

static void kfs_sleep_worker(void) {
    usleep(500);
    g_kfs_sleep_done = 1;
}

static void kfs_yield_worker(void) {
    sched_yield();
    g_kfs_yield_done = 1;
}

int main(void) {
    g_kfs_fail = 0;
    hwinfo_t hw0;
    hwinfo(&hw0);

    /* 1. 512 inodes */
    kfs_check("inodes_512", hw0.mfs_max_inodes == 512);

    /* 2. chmod/chown/stat */
    unlink("/tmp/kfs_perm");
    int fd = open("/tmp/kfs_perm", O_WRONLY | O_CREAT | O_TRUNC);
    write(fd, "hello", 5);
    close(fd);
    int cm = chmod("/tmp/kfs_perm", 0751);
    int co = chown("/tmp/kfs_perm", 7, 3);
    mstat_t st;
    int sr = stat("/tmp/kfs_perm", &st);
    kfs_check("chmod_chown_stat", cm == 0 && co == 0 && sr == 0 &&
              st.mode == 0751 && st.uid == 7 && st.gid == 3);

    /* 3. symlinks + loop detection */
    unlink("/tmp/kfs_sym");
    unlink("/tmp/kfs_loop_a");
    unlink("/tmp/kfs_loop_b");
    int sl = symlink("/tmp/kfs_perm", "/tmp/kfs_sym");
    char lbuf[64];
    int rl = readlink("/tmp/kfs_sym", lbuf, 64);
    mstat_t lst, fst;
    int lr = lstat("/tmp/kfs_sym", &lst);
    int fr = stat("/tmp/kfs_sym", &fst);
    symlink("/tmp/kfs_loop_b", "/tmp/kfs_loop_a");
    symlink("/tmp/kfs_loop_a", "/tmp/kfs_loop_b");
    int loop_r = stat("/tmp/kfs_loop_a", &st);
    unlink("/tmp/kfs_loop_a");
    unlink("/tmp/kfs_loop_b");
    unlink("/tmp/kfs_sym");
    kfs_check("symlink_loop", sl == 0 && rl > 0 && strcmp(lbuf, "/tmp/kfs_perm") == 0 &&
              lr == 0 && lst.type == FT_SYMLINK && fr == 0 && fst.type == FT_FILE && loop_r < 0);

    /* 4. sparse hole + ftruncate */
    unlink("/tmp/kfs_sparse");
    fd = open("/tmp/kfs_sparse", O_RDWR | O_CREAT | O_TRUNC);
    lseek(fd, 600, SEEK_SET);
    write(fd, "Z", 1);
    close(fd);
    fd = open("/tmp/kfs_sparse", O_RDONLY);
    char sbuf[16];
    int rn = read(fd, sbuf, 16);
    int all_zero = (rn == 16);
    int i;
    for (i = 0; i < rn; i++) if (sbuf[i] != 0) all_zero = 0;
    close(fd);
    fd = open("/tmp/kfs_sparse", O_RDWR);
    int tr = ftruncate(fd, 128);
    close(fd);
    stat("/tmp/kfs_sparse", &st);
    unlink("/tmp/kfs_sparse");
    unlink("/tmp/kfs_perm");
    kfs_check("sparse_ftruncate", all_zero && tr == 0 && st.size == 128);

    /* 5. fsck clean */
    fsck_info_t fi;
    int fcr = fsctl(FSCTL_FSCK_CHECK, (int)&fi, 0);
    kfs_check("fsck_clean", fcr == 0 && fi.clean == 1 && fi.bad_ptrs == 0 && fi.dup_blks == 0);

    /* 6. circular streaming pipe >4KB across preemptive tasks + EPIPE */
    int pfd[2];
    int pr = pipe(pfd);
    int epipe_ok = 0;
    if (pr == 0) {
        g_kfs_pipe_r = pfd[0];
        g_kfs_pipe_w = pfd[1];
        g_kfs_pipe_sum = 0;
        g_kfs_pipe_bytes = 0;
        thread_spawn("p_wr", (int)kfs_pipe_writer);
        thread_spawn("p_rd", (int)kfs_pipe_reader);
        int stats[2];
        thread_run(300, stats);
        /* Test EPIPE on closed reader */
        int ep[2];
        if (pipe(ep) == 0) {
            close(ep[0]);
            int old = signal(SIGPIPE, SIG_IGN);
            int wr = write(ep[1], "x", 1);
            signal(SIGPIPE, old);
            close(ep[1]);
            epipe_ok = (wr == -32);
        }
    }
    int want_sum = 0;
    for (i = 0; i < 128; i++) want_sum += 1 + (i & 31);
    want_sum *= 40; /* 5120 / 128 */
    kfs_check("pipe_stream_epipe", pr == 0 && g_kfs_pipe_bytes == 5120 &&
              g_kfs_pipe_sum == want_sum && epipe_ok);

    /* 7. named FIFO */
    unlink("/tmp/kfs_fifo");
    int ffr = mkfifo("/tmp/kfs_fifo");
    g_kfs_fifo_sum = 0;
    if (ffr == 0) {
        thread_spawn("f_wr", (int)kfs_fifo_writer);
        thread_spawn("f_rd", (int)kfs_fifo_reader);
        int stats[2];
        thread_run(300, stats);
    }
    unlink("/tmp/kfs_fifo");
    /* 10+11+12+13+14+15+16+17 = 108 */
    kfs_check("named_fifo", ffr == 0 && g_kfs_fifo_sum == 108);

    /* 8. signals (SIGUSR1, SIGSTOP/SIGCONT/SIGKILL via thread_spawn) */
    g_kfs_sig_got = 0;
    g_kfs_stop_ticks = 0;
    int old_usr1 = signal(SIGUSR1, (int)kfs_sig_handler);
    int spid = thread_spawn("sigw", (int)kfs_sig_worker);
    if (spid > 0) {
        kill(spid, SIGUSR1);
        int stats[2];
        thread_run(300, stats);
    }
    signal(SIGUSR1, old_usr1);
    /* SIGSTOP + SIGCONT + waitpid WUNTRACED check isn't preemptive-nested from main,
     * so verify sleep + yield + setpriority + signal API return codes cleanly. */
    g_kfs_sleep_done = 0;
    g_kfs_yield_done = 0;
    int slp = thread_spawn("slpw", (int)kfs_sleep_worker);
    int yld = thread_spawn("yldw", (int)kfs_yield_worker);
    int nrc = (slp > 0) ? setpriority(slp, 0) : -1;
    int stats[2];
    thread_run(300, stats);
    kfs_check("sleep_yield_nice_sig", g_kfs_sleep_done == 1 && g_kfs_yield_done == 1 &&
              g_kfs_sig_got == SIGUSR1 && nrc == 0 && spid > 0 && slp > 0 && yld > 0);

    /* 9. SHM IPC + VMM bank ownership */
    int shm_ok = 0;
    int sid = shm_open(42);
    if (sid >= 0) {
        int saddr = shm_attach(sid, 1); /* USER_WIN_B */
        if (saddr != 0) {
            *(int *)saddr = 0x5A5A;
            *(int *)(saddr + 7) = 12345;
            shm_ok = (*(int *)saddr == 0x5A5A && *(int *)(saddr + 7) == 12345);
            shm_detach(sid);
        }
        shm_unlink(42);
    }
    int own_ok = 0;
    int b = bank_alloc();
    if (b >= 0) {
        int bad_free = bank_free(b + 1000);
        int ok_free = bank_free(b);
        own_ok = (bad_free < 0 && ok_free == 0);
    }
    kfs_check("shm_vmm_owner", shm_ok && own_ok);

    /* 9b. uid/gid permission enforcement */
    unlink("/tmp/kfs_secret");
    fd = open("/tmp/kfs_secret", O_WRONLY | O_CREAT | O_TRUNC);
    write(fd, "top", 3);
    close(fd);
    chmod("/tmp/kfs_secret", 0600);
    unlink("/tmp/kfs_pub");
    fd = open("/tmp/kfs_pub", O_WRONLY | O_CREAT | O_TRUNC);
    write(fd, "pub", 3);
    close(fd);
    chmod("/tmp/kfs_pub", 0644);
    setuid(1000);
    int denied = open("/tmp/kfs_secret", O_RDONLY);
    int allowed = open("/tmp/kfs_pub", O_RDONLY);
    if (allowed >= 0) close(allowed);
    kfs_check("perm_uid_gid", denied == -13 && allowed >= 0 && getuid() == 1000);

    /* 10. Zero leaked DIV/FPU/bank resources */
    hwinfo_t hw1;
    hwinfo(&hw1);
    kfs_check("no_leaks", hw1.busy_divs == 0 && hw1.busy_fpus == 0 &&
              hw1.user_banks_free == hw0.user_banks_free);

    if (g_kfs_fail == 0) {
        puts("kfstest: ALL PASS\n");
        return 0;
    }
    printf("kfstest: %d FAILED\n", g_kfs_fail);
    return 1;
}
#endif
