#ifndef MAYNIX_COREUTILS_H
#define MAYNIX_COREUTILS_H

#include "../include/maynix/hw.h"
#include "../include/maynix/syscall.h"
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
#include "../toolchain/cc.h"
#include "../toolchain/as.h"
#include "../toolchain/dis.h"

/* ============================================================================
 * MAYNIX Core Utilities, Resource Inspectors, HW Benchmarks & System Programs
 * ============================================================================ */

int g_mx_a;
int g_mx_b;
int g_mx_last;
int g_mx_interleaves;

static void mx_task_alpha(void) {
    int i;
    for (i = 0; i < 30; i++) {
        int d;
        for (d = 0; d < 25; d++) {}
        g_mx_a++;
        if (g_mx_last == 2) g_mx_interleaves++;
        g_mx_last = 1;
    }
}

static void mx_task_beta(void) {
    int i;
    for (i = 0; i < 30; i++) {
        int d;
        for (d = 0; d < 25; d++) {}
        g_mx_b++;
        if (g_mx_last == 1) g_mx_interleaves++;
        g_mx_last = 2;
    }
}

static int cmd_preempt(void) {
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

static int cmd_ls(const char *path) {
    int dir = (path && path[0]) ? mfs_resolve(g_cwd, path) : g_cwd;
    if (dir < 0) { k_puts("ls: not found\n"); return 1; }
    if (g_inodes[dir].type != FT_DIR) {
        k_puts(g_inodes[dir].name); k_putc('\n');
        return 0;
    }
    int i;
    for (i = 1; i < MFS_MAX_INODES; i++) {
        if (g_inodes[i].used && g_inodes[i].parent == dir) {
            int t = g_inodes[i].type;
            if (t == FT_DIR)      k_puts("d ");
            else if (t == FT_BIN) k_puts("x ");
            else if (t == FT_DEV) k_puts("c ");
            else                  k_puts("- ");
            k_putint(g_inodes[i].size);
            k_putc('\t');
            k_puts(g_inodes[i].name);
            if (t == FT_DIR) k_putc('/');
            k_putc('\n');
        }
    }
    return 0;
}

static int cmd_cat(const char *path) {
    if (!path || !path[0]) {
        while (1) {
            int c = k_getc_in();
            if (c < 0) break;
            k_putc(c);
        }
        return 0;
    }
    int ino = mfs_resolve(g_cwd, path);
    if (ino < 0 || g_inodes[ino].type == FT_DIR) {
        k_puts("cat: cannot open "); k_puts(path); k_putc('\n');
        return 1;
    }
    if (g_inodes[ino].type == FT_DEV) return 0;
    int *data = mfs_slot_ptr(g_inodes[ino].slot);
    int i;
    for (i = 0; i < g_inodes[ino].size; i++) k_putc(data[i]);
    return 0;
}

static int cmd_head(const char *path) {
    int lines = 0;
    if (path && path[0]) {
        int ino = mfs_resolve(g_cwd, path);
        if (ino < 0 || g_inodes[ino].slot < 0) { k_puts("head: cannot open\n"); return 1; }
        int *data = mfs_slot_ptr(g_inodes[ino].slot);
        int i;
        for (i = 0; i < g_inodes[ino].size && lines < 5; i++) {
            k_putc(data[i]);
            if (data[i] == '\n') lines++;
        }
    } else {
        while (lines < 5) {
            int c = k_getc_in();
            if (c < 0) break;
            k_putc(c);
            if (c == '\n') lines++;
        }
    }
    return 0;
}

static int cmd_wc(const char *path) {
    int lines = 0, words = 0, chars = 0, in_word = 0;
    if (path && path[0]) {
        int ino = mfs_resolve(g_cwd, path);
        if (ino < 0 || g_inodes[ino].slot < 0) { k_puts("wc: cannot open\n"); return 1; }
        int *data = mfs_slot_ptr(g_inodes[ino].slot);
        int i;
        for (i = 0; i < g_inodes[ino].size; i++) {
            int c = data[i];
            chars++;
            if (c == '\n') lines++;
            if (k_isspace(c)) in_word = 0;
            else if (!in_word) { in_word = 1; words++; }
        }
    } else {
        while (1) {
            int c = k_getc_in();
            if (c < 0) break;
            chars++;
            if (c == '\n') lines++;
            if (k_isspace(c)) in_word = 0;
            else if (!in_word) { in_word = 1; words++; }
        }
    }
    k_putint(lines); k_putc(' ');
    k_putint(words); k_putc(' ');
    k_putint(chars); k_putc('\n');
    return 0;
}

static int cmd_grep(const char *pat, const char *path) {
    if (!pat || !pat[0]) { k_puts("usage: grep <pat> [file]\n"); return 1; }
    char line[128];
    int lpos = 0;
    if (path && path[0]) {
        int ino = mfs_resolve(g_cwd, path);
        if (ino < 0 || g_inodes[ino].slot < 0) { k_puts("grep: cannot open\n"); return 1; }
        int *data = mfs_slot_ptr(g_inodes[ino].slot);
        int i;
        for (i = 0; i <= g_inodes[ino].size; i++) {
            int c = (i < g_inodes[ino].size) ? data[i] : '\n';
            if (c == '\n') {
                line[lpos] = 0;
                if (lpos > 0 && k_strstr(line, pat) >= 0) { k_puts(line); k_putc('\n'); }
                lpos = 0;
            } else if (lpos < 127) line[lpos++] = c;
        }
    } else {
        while (1) {
            int c = k_getc_in();
            if (c < 0 || c == '\n') {
                line[lpos] = 0;
                if (lpos > 0 && k_strstr(line, pat) >= 0) { k_puts(line); k_putc('\n'); }
                lpos = 0;
                if (c < 0) break;
            } else if (lpos < 127) line[lpos++] = c;
        }
    }
    return 0;
}

static int cmd_cp(const char *src, const char *dst) {
    int sino = mfs_resolve(g_cwd, src);
    if (sino < 0 || g_inodes[sino].slot < 0) { k_puts("cp: source not found\n"); return 1; }
    int dino = mfs_create(g_cwd, dst, g_inodes[sino].type);
    if (dino < 0) { k_puts("cp: cannot create dest\n"); return 1; }
    /* Copy via g_exec_buf since src and dst might be in different SHRAM banks */
    int sz = g_inodes[sino].size;
    int *sbuf = mfs_slot_ptr(g_inodes[sino].slot);
    int i;
    for (i = 0; i < sz; i++) g_exec_buf[i] = sbuf[i];
    int *dbuf = mfs_slot_ptr(g_inodes[dino].slot);
    for (i = 0; i < sz; i++) dbuf[i] = g_exec_buf[i];
    if (g_inodes[sino].type == FT_FILE && sz < MFS_DATA_CAP) dbuf[sz] = 0;
    g_inodes[dino].size = sz;
    return 0;
}

static int cmd_mv(const char *src, const char *dst) {
    if (cmd_cp(src, dst) != 0) return 1;
    return mfs_unlink(g_cwd, src) == 0 ? 0 : 1;
}

static int cmd_stat(const char *path) {
    int ino = mfs_resolve(g_cwd, path);
    if (ino < 0) { k_puts("stat: not found\n"); return 1; }
    k_puts("ino="); k_putint(ino);
    k_puts(" type="); k_putint(g_inodes[ino].type);
    k_puts(" size="); k_putint(g_inodes[ino].size);
    k_puts(" slot="); k_putint(g_inodes[ino].slot);
    k_puts(" name="); k_puts(g_inodes[ino].name);
    k_putc('\n');
    return 0;
}

static int cmd_ps(void) {
    int i;
    k_puts("PID  NAME             STATE   TICKS\n");
    for (i = 0; i < MAX_PROCS; i++) {
        if (g_proc_name[i * 16] != 0) {
            k_puts("  "); k_putint(i); k_puts("  ");
            char *nm = &g_proc_name[i * 16];
            int len = k_strlen(nm);
            int p;
            k_puts(nm);
            for (p = len; p < 17; p++) k_putc(' ');
            k_puts(g_proc_state[i] ? "READY   " : "DONE    ");
            k_putint(g_proc_ticks[i]); k_putc('\n');
        }
    }
    return 0;
}

static int cmd_df(void) {
    int inos = 0, slots = 0, i;
    for (i = 0; i < MFS_MAX_INODES; i++) if (g_inodes[i].used) inos++;
    for (i = 0; i < MFS_MAX_SLOTS; i++)  if (g_slot_used[i]) slots++;
    k_puts("MFS2 (SHRAM banks 2..7): inodes="); k_putint(inos); k_putc('/'); k_putint(MFS_MAX_INODES);
    k_puts(" slots="); k_putint(slots); k_putc('/'); k_putint(MFS_MAX_SLOTS);
    k_puts(" lba="); k_putint(g_boot_mfs_lba); k_putc('\n');
    return 0;
}

static int cmd_free(void) {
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

static int cmd_lsmem(void) {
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

static int cmd_lstiles(void) {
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

static int cmd_dmesg(void) {
    k_puts("MAYNIX 1.0 boot_stage="); k_putint(g_boot_stage);
    k_puts(" arch="); k_puts(hw_is_64bit() ? "64" : "32");
    k_puts(" smp="); k_putint(hw_core_count());
    k_puts(" tiles="); k_putint(g_boot_tiles);
    k_puts(" mfs_lba="); k_putint(g_boot_mfs_lba);
    k_puts(" boot_cyc="); k_putint(g_boot_cycles);
    k_putc('\n');
    return 0;
}

static int cmd_uname(void) {
    k_puts("MAYNIX 1.0 ");
    k_puts(hw_is_64bit() ? "mayn64" : "mayn32");
    k_puts(" smp="); k_putint(hw_core_count());
    k_puts(" stage="); k_putint(g_boot_stage);
    k_putc('\n');
    return 0;
}

static int cmd_cores(void) {
    int nc = hw_core_count();
    int c;
    k_puts("CORE  STATUS\n");
    for (c = 0; c < nc; c++) {
        k_puts("   "); k_putint(c); k_puts("  ");
        if (c == hw_core_id()) k_puts("RUNNING\n");
        else if (drv_core_is_halted(c)) k_puts("HALTED\n");
        else k_puts("ACTIVE\n");
    }
    return 0;
}

static int cmd_hwbench(void) {
    int t0, t1;
    int b1 = vmm_bank_alloc(1);
    int b2 = vmm_bank_alloc(1);
    t0 = hw_cycles();
    drv_dma_fill(b1 * VMM_BANK_WORDS, 64, 0xCAFE);
    drv_dma_bank_copy(b1, b2, 64);
    t1 = hw_cycles();
    int p2 = vmm_map_user_bank(0, b2);
    int dma_ok = (peek(p2) == 0xCAFE && peek(p2 + 63) == 0xCAFE);
    vmm_bank_free(b1);
    vmm_bank_free(b2);
    k_puts("DMA bank-copy (64w): "); k_puts(dma_ok ? "OK" : "FAIL");
    k_puts(" ("); k_putint(t1 - t0); k_puts(" cyc)\n");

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

static int cmd_smpbench(void) {
    int t0 = hw_cycles();
    int cmask = 0;
    int sum = drv_smp_parallel_map(6, 3, &cmask); /* 1^2 + 2^2 + ... + 6^2 = 91 */
    int t1 = hw_cycles();
    k_puts("SMP parallel map (6 mul jobs): sum="); k_putint(sum);
    k_puts(" core_mask="); k_putint(cmask);
    k_puts(" ("); k_putint(t1 - t0); k_puts(" cyc)\n");
    return 0;
}

static int cmd_gui(void) {
    drv_fb_clear(drv_rgb(12, 18, 30));
    drv_fb_rect(0, 0, 256, 18, drv_rgb(30, 80, 140));
    drv_fb_text(6, 5, "MAYNIX 1.0 WORKSTATION", drv_rgb(255, 255, 255), drv_rgb(30, 80, 140));
    drv_fb_rect(8, 28, 240, 148, drv_rgb(20, 28, 44));
    drv_fb_text(16, 40, "Stage-2 Boot + Banked VMM", drv_rgb(100, 255, 180), drv_rgb(20, 28, 44));
    drv_fb_text(16, 56, "Self-Hosting Optimizing CC", drv_rgb(255, 220, 100), drv_rgb(20, 28, 44));
    drv_fb_present();
    k_puts("gui: rendered dashboard frame\n");
    return 0;
}

static int mfs_read_cstr(int ino, char *out, int cap) {
    if (ino < 0 || g_inodes[ino].type != FT_FILE || g_inodes[ino].slot < 0) return -1;
    int *data = mfs_slot_ptr(g_inodes[ino].slot);
    int n = g_inodes[ino].size;
    if (n >= cap) n = cap - 1;
    int i;
    for (i = 0; i < n; i++) out[i] = data[i];
    out[n] = 0;
    return n;
}

char g_tc_src[MFS_DATA_CAP];

static int cmd_cc(const char *src_path, const char *out_path, int opt_lvl) {
    int sino = mfs_resolve(g_cwd, src_path);
    if (mfs_read_cstr(sino, g_tc_src, MFS_DATA_CAP) < 0) {
        k_puts("cc: cannot read "); k_puts(src_path); k_putc('\n');
        return 1;
    }
    const char *target = (out_path && out_path[0]) ? out_path : "a.out";
    int oino = mfs_create(g_cwd, target, FT_BIN);
    if (oino < 0) { k_puts("cc: cannot create output\n"); return 1; }
    int words = maynix_cc_compile(g_tc_src, oino, opt_lvl);
    if (words < 0) {
        mfs_unlink(g_cwd, target);
        k_puts("cc: compile error (pos="); k_putint(g_cc_pos);
        k_puts(" len="); k_putint(g_cc_len); k_puts(")\n");
        return 1;
    }
    k_puts("cc -O"); k_putint(opt_lvl); k_puts(": "); k_puts(target); k_puts(" (");
    k_putint(words); k_puts(hw_is_64bit() ? "w MEXE64)\n" : "w MEXE32)\n");
    return 0;
}

static int cmd_as(const char *src_path, const char *out_path) {
    int sino = mfs_resolve(g_cwd, src_path);
    if (mfs_read_cstr(sino, g_tc_src, MFS_DATA_CAP) < 0) {
        k_puts("as: cannot read "); k_puts(src_path); k_putc('\n');
        return 1;
    }
    const char *target = (out_path && out_path[0]) ? out_path : "a.out";
    int oino = mfs_create(g_cwd, target, FT_BIN);
    if (oino < 0) { k_puts("as: cannot create output\n"); return 1; }
    int words = maynix_as_assemble(g_tc_src, oino);
    if (words < 0) {
        mfs_unlink(g_cwd, target);
        k_puts("as: assemble error\n");
        return 1;
    }
    k_puts("as: "); k_puts(target); k_puts(" (");
    k_putint(words); k_puts(hw_is_64bit() ? "w MEXE64)\n" : "w MEXE32)\n");
    return 0;
}

#endif
