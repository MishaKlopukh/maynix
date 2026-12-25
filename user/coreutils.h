#ifndef MAYNIX_COREUTILS_H
#define MAYNIX_COREUTILS_H

#include "../include/maynix/hw.h"
#include "../include/maynix/syscall.h"
#include "../include/libc/string.h"
#include "../kernel/kmem.h"
#include "../kernel/fs.h"
#include "../kernel/io.h"
#include "../kernel/proc.h"
#include "../kernel/syscall.h"
#include "../toolchain/cc.h"
#include "../toolchain/as.h"

/* ============================================================================
 * MAYNIX Core Utilities & Built-In Programs
 * ============================================================================ */

/* Preemptive concurrency demo threads */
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
        /* Read from stdin / pipe */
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

static int cmd_wc(const char *path) {
    int lines = 0;
    int words = 0;
    int chars = 0;
    int in_word = 0;

    if (path && path[0]) {
        int ino = mfs_resolve(g_cwd, path);
        if (ino < 0 || g_inodes[ino].slot < 0) {
            k_puts("wc: cannot open "); k_puts(path); k_putc('\n');
            return 1;
        }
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
        if (ino < 0 || g_inodes[ino].slot < 0) {
            k_puts("grep: cannot open "); k_puts(path); k_putc('\n');
            return 1;
        }
        int *data = mfs_slot_ptr(g_inodes[ino].slot);
        int i;
        for (i = 0; i <= g_inodes[ino].size; i++) {
            int c = (i < g_inodes[ino].size) ? data[i] : '\n';
            if (c == '\n') {
                line[lpos] = 0;
                if (lpos > 0 && k_strstr(line, pat) >= 0) {
                    k_puts(line); k_putc('\n');
                }
                lpos = 0;
            } else if (lpos < 127) {
                line[lpos++] = c;
            }
        }
    } else {
        while (1) {
            int c = k_getc_in();
            if (c < 0 || c == '\n') {
                line[lpos] = 0;
                if (lpos > 0 && k_strstr(line, pat) >= 0) {
                    k_puts(line); k_putc('\n');
                }
                lpos = 0;
                if (c < 0) break;
            } else if (lpos < 127) {
                line[lpos++] = c;
            }
        }
    }
    return 0;
}

static int cmd_cp(const char *src, const char *dst) {
    int sino = mfs_resolve(g_cwd, src);
    if (sino < 0 || g_inodes[sino].slot < 0) { k_puts("cp: source not found\n"); return 1; }
    int dino = mfs_create(g_cwd, dst, g_inodes[sino].type);
    if (dino < 0) { k_puts("cp: cannot create dest\n"); return 1; }
    int *sbuf = mfs_slot_ptr(g_inodes[sino].slot);
    int *dbuf = mfs_slot_ptr(g_inodes[dino].slot);
    int i;
    for (i = 0; i < g_inodes[sino].size; i++) dbuf[i] = sbuf[i];
    if (g_inodes[sino].type == FT_FILE) dbuf[g_inodes[sino].size] = 0;
    g_inodes[dino].size = g_inodes[sino].size;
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
    int inos = 0;
    int slots = 0;
    int i;
    for (i = 0; i < MFS_MAX_INODES; i++) if (g_inodes[i].used) inos++;
    for (i = 0; i < MFS_MAX_SLOTS; i++)  if (g_slot_used[i]) slots++;
    k_puts("MFS: inodes "); k_putint(inos); k_putc('/'); k_putint(MFS_MAX_INODES);
    k_puts(" | blocks "); k_putint(slots); k_putc('/'); k_putint(MFS_MAX_SLOTS);
    k_putc('\n');
    return 0;
}

static int cmd_free(void) {
    int u, f, b;
    kmem_stats(&u, &f, &b);
    k_puts("kmem: used="); k_putint(u);
    k_puts(" free="); k_putint(f);
    k_puts(" blocks="); k_putint(b);
    k_putc('\n');
    return 0;
}

static int cmd_uname(void) {
    k_puts("MAYNIX 0.1 ");
    k_puts(hw_is_64bit() ? "mayn64" : "mayn32");
    k_puts(" smp="); k_putint(hw_core_count());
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
        else if (core_is_halted(c)) k_puts("HALTED\n");
        else k_puts("ACTIVE\n");
    }
    return 0;
}

/* Helper to read an MFS FT_FILE into a char buffer for cc/as */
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

static int cmd_cc(const char *src_path, const char *out_path) {
    int sino = mfs_resolve(g_cwd, src_path);
    if (mfs_read_cstr(sino, g_tc_src, MFS_DATA_CAP) < 0) {
        k_puts("cc: cannot read "); k_puts(src_path); k_putc('\n');
        return 1;
    }
    const char *target = (out_path && out_path[0]) ? out_path : "a.out";
    int oino = mfs_create(g_cwd, target, FT_BIN);
    if (oino < 0) { k_puts("cc: cannot create output\n"); return 1; }
    int words = maynix_cc_compile(g_tc_src, oino);
    if (words < 0) {
        mfs_unlink(g_cwd, target);
        k_puts("cc: compile error (pos="); k_putint(g_cc_pos);
        k_puts(" len="); k_putint(g_cc_len); k_puts(")\n");
        return 1;
    }
    k_puts("cc: "); k_puts(target); k_puts(" (");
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
