#include "coreutils.h"
#include "bins.h"
#include "wm.h"
#include "../include/libc/unistd.h"
#include "../toolchain/dis.h"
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
#include "../toolchain/cc_api.h"
#include "../toolchain/dis.h"

/* ============================================================================
 * MAYNIX Core Utilities, Resource Inspectors, HW Benchmarks & System Programs
 * ============================================================================ */

int g_mx_a;
int g_mx_b;
int g_mx_last;
int g_mx_interleaves;

void mx_task_alpha(void) {
    int i;
    for (i = 0; i < 30; i++) {
        int d;
        for (d = 0; d < 25; d++) {}
        g_mx_a++;
        if (g_mx_last == 2) g_mx_interleaves++;
        g_mx_last = 1;
    }
}

void mx_task_beta(void) {
    int i;
    for (i = 0; i < 30; i++) {
        int d;
        for (d = 0; d < 25; d++) {}
        g_mx_b++;
        if (g_mx_last == 1) g_mx_interleaves++;
        g_mx_last = 2;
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

int cmd_ls(const char *path) {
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

int cmd_cat(const char *path) {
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

int cmd_head(const char *path) {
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

int cmd_wc(const char *path) {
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

int cmd_grep(const char *pat, const char *path) {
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

int cmd_cp(const char *src, const char *dst) {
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

int cmd_mv(const char *src, const char *dst) {
    if (cmd_cp(src, dst) != 0) return 1;
    return mfs_unlink(g_cwd, src) == 0 ? 0 : 1;
}

int cmd_stat(const char *path) {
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

int cmd_ps(void) {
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

int cmd_df(void) {
    int inos = 0, slots = 0, i;
    for (i = 0; i < MFS_MAX_INODES; i++) if (g_inodes[i].used) inos++;
    for (i = 0; i < MFS_MAX_SLOTS; i++)  if (g_slot_used[i]) slots++;
    k_puts("MFS2 (SHRAM banks 2..7): inodes="); k_putint(inos); k_putc('/'); k_putint(MFS_MAX_INODES);
    k_puts(" slots="); k_putint(slots); k_putc('/'); k_putint(MFS_MAX_SLOTS);
    k_puts(" lba="); k_putint(g_boot_mfs_lba); k_putc('\n');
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
    k_puts("CORE  STATUS\n");
    for (c = 0; c < nc; c++) {
        k_puts("   "); k_putint(c); k_puts("  ");
        if (c == hw_core_id()) k_puts("RUNNING\n");
        else if (drv_core_is_halted(c)) k_puts("HALTED\n");
        else k_puts("ACTIVE\n");
    }
    return 0;
}

int cmd_hwbench(void) {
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

int cmd_smpbench(void) {
    int t0 = hw_cycles();
    int cmask = 0;
    int sum = drv_smp_parallel_map(6, 3, &cmask); /* 1^2 + 2^2 + ... + 6^2 = 91 */
    int t1 = hw_cycles();
    k_puts("SMP parallel map (6 mul jobs): sum="); k_putint(sum);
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

static void gui_render_desktop(const char *status_msg, int last_val, int clicks) {
    int bg = drv_rgb(14, 20, 34);
    int bar = drv_rgb(28, 74, 138);
    int pan = drv_rgb(22, 32, 52);
    int fg = drv_rgb(235, 242, 255);
    int grn = drv_rgb(90, 245, 165);
    int ylw = drv_rgb(255, 215, 95);
    int btn = drv_rgb(42, 66, 108);
    int qbtn = drv_rgb(140, 42, 54);

    drv_fb_clear(bg);
    drv_fb_rect(0, 0, 256, 16, bar);
    drv_fb_text(4, 4, hw_is_64bit() ? "MAYNIX 1.0 (MAYN64)" : "MAYNIX 1.0 (MAYN32)", fg, bar);
    gui_draw_num(208, 4, hw_core_count(), grn, bar);
    drv_fb_text(220, 4, "CPU", fg, bar);

    /* System Info Panel */
    drv_fb_rect(6, 22, 244, 64, pan);
    drv_fb_text(12, 28, "Stage-2 Boot | Banked VMM", grn, pan);
    drv_fb_text(12, 42, "TILES: SHRAM BLK DMA DIV FPU", fg, pan);
    drv_fb_text(12, 56, "BANKS:", ylw, pan);
    int b;
    for (b = 0; b < VMM_NUM_BANKS; b++) {
        int col = drv_rgb(60, 160, 90);
        if (g_bank_owner[b] == -2) col = drv_rgb(220, 90, 80);
        else if (g_bank_owner[b] == -1) col = drv_rgb(70, 140, 230);
        else if (g_bank_owner[b] > 0) col = drv_rgb(235, 185, 60);
        drv_fb_rect(64 + b * 11, 56, 9, 8, col);
    }
    drv_fb_text(12, 70, "MFS2: SHRAM Banks 2..7", fg, pan);

    /* Interactive Action Buttons */
    drv_fb_rect(6,   94, 58, 24, btn); drv_fb_text(14,  102, "SMP",   fg, btn);
    drv_fb_rect(68,  94, 58, 24, btn); drv_fb_text(76,  102, "BENCH", fg, btn);
    drv_fb_rect(130, 94, 58, 24, btn); drv_fb_text(134, 102, "SCHED", fg, btn);
    drv_fb_rect(192, 94, 58, 24, qbtn); drv_fb_text(204, 102, "QUIT", fg, qbtn);

    /* Status / Output Console Panel */
    drv_fb_rect(6, 126, 244, 58, pan);
    drv_fb_text(12, 134, "STATUS:", ylw, pan);
    drv_fb_text(12, 148, status_msg, grn, pan);
    drv_fb_text(12, 166, "VAL=", fg, pan);
    gui_draw_num(46, 166, last_val, ylw, pan);
    drv_fb_text(124, 166, "CLICKS=", fg, pan);
    gui_draw_num(182, 166, clicks, fg, pan);

    drv_fb_present();
}

int cmd_gui(int interactive) {
    int clicks = 0;
    int last_val = 0;
    const char *msg = "Click a button or press Q";
    gui_render_desktop(msg, last_val, clicks);
    if (!interactive) {
        k_puts("gui: rendered dashboard frame\n");
        return 0;
    }
    while (1) {
        vmm_map_win(GFX_WIN, TILE_PS2, 0);
        int ev = peek(GFX_WIN_BASE + 2); /* blocking pop */
        int etype = (ev >> 24) & 255;
        if (etype == 6) break; /* EV_QUIT */
        if (etype == 1) {      /* EV_KEY_DOWN */
            int key = ev & 255;
            if (key == 'q' || key == 'Q' || key == 27) break;
        }
        if (etype == 3) {      /* EV_MOUSE_DOWN */
            int mx = ev & 4095;
            int my = (ev >> 12) & 4095;
            clicks++;
            if (my >= 94 && my <= 118) {
                if (mx >= 6 && mx < 64) {
                    int cm = 0;
                    last_val = drv_smp_parallel_map(6, 3, &cm);
                    msg = "SMP 6-job map -> sum=91";
                } else if (mx >= 68 && mx < 126) {
                    int fa = drv_fpu_itof(10), fb = drv_fpu_itof(4);
                    int fc = drv_fpu_itof(6),  fd = drv_fpu_itof(2);
                    last_val = drv_fpu_ftoi(drv_fpu_div(drv_fpu_mul(drv_fpu_add(fa, fb), fc), fd));
                    msg = "HW FPU ((10+4)*6/2)=42";
                } else if (mx >= 130 && mx < 188) {
                    g_mx_a = 0; g_mx_b = 0; g_mx_last = 0; g_mx_interleaves = 0;
                    proc_init();
                    proc_spawn("alpha", fn_addr(mx_task_alpha));
                    proc_spawn("beta",  fn_addr(mx_task_beta));
                    proc_run_preempt(400);
                    last_val = g_mx_interleaves;
                    msg = "Preempt: 2 procs done!";
                } else if (mx >= 192 && mx < 250) {
                    break;
                }
            }
            gui_render_desktop(msg, last_val, clicks);
        }
    }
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

int cmd_cc(const char *src_path, const char *out_path, int opt_lvl) {
    int sino = mfs_resolve(g_cwd, src_path);
    if (mfs_read_cstr(sino, g_tc_src, MFS_DATA_CAP) < 0) {
        k_puts("cc: cannot read "); k_puts(src_path); k_putc('\n');
        return 1;
    }
    const char *target = (out_path && out_path[0]) ? out_path : "a.out";
    int oino = mfs_create(g_cwd, target, FT_BIN);
    if (oino < 0) { k_puts("cc: cannot create output\n"); return 1; }
    int words = maynix_cc_compile_obj(g_tc_src, oino, opt_lvl);
    if (words < 0) {
        mfs_unlink(g_cwd, target);
        k_puts("cc: compile error\n");
        return 1;
    }
    k_puts("cc -O"); k_putint(opt_lvl); k_puts(": "); k_puts(target); k_puts(" (");
    k_putint(words); k_puts(hw_is_64bit() ? "w MEXE64)\n" : "w MEXE32)\n");
    return 0;
}

int cmd_as(const char *src_path, const char *out_path) {
    int sino = mfs_resolve(g_cwd, src_path);
    if (mfs_read_cstr(sino, g_tc_src, MFS_DATA_CAP) < 0) {
        k_puts("as: cannot read "); k_puts(src_path); k_putc('\n');
        return 1;
    }
    const char *target = (out_path && out_path[0]) ? out_path : "a.out";
    int oino = mfs_create(g_cwd, target, FT_BIN);
    if (oino < 0) { k_puts("as: cannot create output\n"); return 1; }
    int words = maynix_as_assemble_obj(g_tc_src, oino);
    if (words < 0) {
        mfs_unlink(g_cwd, target);
        k_puts("as: assemble error\n");
        return 1;
    }
    k_puts("as: "); k_puts(target); k_puts(" (");
    k_putint(words); k_puts(hw_is_64bit() ? "w MEXE64)\n" : "w MEXE32)\n");
    return 0;
}

/* Thin MEXT entrypoints for system diagnostic / graphical /bin/* tools */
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
static int bin_gui_main(void) {
    return cmd_gui(u_argc() >= 2 && k_strcmp(u_argv(1), "-i") == 0);
}
static int bin_wm_main(void) {
    return cmd_wm(u_argc() >= 2 && k_strcmp(u_argv(1), "-i") == 0);
}

void user_install_bins(void) {
    /* Pure userspace libc utilities (user/bins.c & user/vi.c) */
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
    /* Self-hosted toolchain executables (dispatch native cc_native/as_native/ld_native) */
    mfs_install_bin("cc",       fn_addr(bin_cc_main));
    mfs_install_bin("as",       fn_addr(bin_as_main));
    mfs_install_bin("ld",       fn_addr(bin_ld_main));
    /* System & graphical utilities */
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
    mfs_install_bin("dis",      fn_addr(bin_dis_main));
    mfs_install_bin("gui",      fn_addr(bin_gui_main));
    mfs_install_bin("wm",       fn_addr(bin_wm_main));
}
