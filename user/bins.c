/* ============================================================================
 * MAYNIX Userspace /bin/* Utilities (user/bins.c)
 *   Pure userspace implementations using ONLY `include/libc/*` syscalls!
 *   Installed as real FT_BIN executables in `/bin/` on the filesystem and
 *   executed by `sh` via PATH lookup + `mexe_exec_argv(ino, argc, argv)`.
 * ============================================================================ */

#include "bins.h"
#include "../include/libc/stdio.h"
#include "../include/libc/unistd.h"
#include "../include/libc/stdlib.h"
#include "../include/libc/string.h"
#include "../include/libc/ctype.h"

static char g_ubuf_a[256];
static char g_ubuf_b[256];

int bin_ls_main(void) {
    int argc = u_argc();
    const char *path = (argc > 1) ? u_argv(1) : "";
    char name[20];
    mstat_t st;
    int idx = 0;
    while (u_readdir(path, idx, name, &st) >= 0) {
        if (st.type == FT_DIR)      u_puts("d ");
        else if (st.type == FT_BIN) u_puts("x ");
        else if (st.type == FT_DEV) u_puts("c ");
        else                        u_puts("- ");
        u_putint(st.size);
        u_putc('\t');
        u_puts(name);
        if (st.type == FT_DIR) u_putc('/');
        u_putc('\n');
        idx++;
    }
    return 0;
}

int bin_cat_main(void) {
    int argc = u_argc();
    if (argc < 2) {
        while (1) {
            int c = u_getc();
            if (c < 0) break;
            u_putc(c);
        }
        return 0;
    }
    int a;
    for (a = 1; a < argc; a++) {
        int n = u_read_file(u_argv(a), g_ubuf_a, 512);
        if (n < 0) { u_puts("cat: cannot open "); u_puts(u_argv(a)); u_putc('\n'); return 1; }
        u_write(STDOUT_FILENO, g_ubuf_a, n);
    }
    return 0;
}

int bin_wc_main(void) {
    int argc = u_argc();
    int lines = 0, words = 0, chars = 0, in_w = 0;
    if (argc > 1) {
        int n = u_read_file(u_argv(1), g_ubuf_a, 512);
        if (n < 0) { u_puts("wc: cannot open\n"); return 1; }
        int i;
        for (i = 0; i < n; i++) {
            int c = g_ubuf_a[i];
            chars++;
            if (c == '\n') lines++;
            if (u_isspace(c)) in_w = 0;
            else if (!in_w) { in_w = 1; words++; }
        }
    } else {
        while (1) {
            int c = u_getc();
            if (c < 0) break;
            chars++;
            if (c == '\n') lines++;
            if (u_isspace(c)) in_w = 0;
            else if (!in_w) { in_w = 1; words++; }
        }
    }
    u_putint(lines); u_putc(' ');
    u_putint(words); u_putc(' ');
    u_putint(chars); u_putc('\n');
    return 0;
}

int bin_grep_main(void) {
    int argc = u_argc();
    if (argc < 2) { u_puts("usage: grep <pat> [file]\n"); return 1; }
    const char *pat = u_argv(1);
    char line[128];
    int lpos = 0;
    if (argc > 2) {
        int n = u_read_file(u_argv(2), g_ubuf_a, 512);
        if (n < 0) { u_puts("grep: cannot open\n"); return 1; }
        int i;
        for (i = 0; i <= n; i++) {
            int c = (i < n) ? g_ubuf_a[i] : '\n';
            if (c == '\n') {
                line[lpos] = 0;
                if (lpos > 0 && k_strstr(line, pat)) { u_puts(line); u_putc('\n'); }
                lpos = 0;
            } else if (lpos < 127) {
                line[lpos++] = c;
            }
        }
    } else {
        while (1) {
            int c = u_getc();
            if (c < 0 || c == '\n') {
                line[lpos] = 0;
                if (lpos > 0 && k_strstr(line, pat)) { u_puts(line); u_putc('\n'); }
                lpos = 0;
                if (c < 0) break;
            } else if (lpos < 127) {
                line[lpos++] = c;
            }
        }
    }
    return 0;
}

int bin_head_main(void) {
    int argc = u_argc();
    int limit = 10;
    const char *path = (const char *)0;
    int a = 1;
    if (a + 1 < argc && k_strcmp(u_argv(a), "-n") == 0) { limit = u_atoi(u_argv(a + 1)); a += 2; }
    if (a < argc) path = u_argv(a);
    int lines = 0;
    if (path) {
        int n = u_read_file(path, g_ubuf_a, 512);
        if (n < 0) { u_puts("head: cannot open\n"); return 1; }
        int i;
        for (i = 0; i < n && lines < limit; i++) {
            u_putc(g_ubuf_a[i]);
            if (g_ubuf_a[i] == '\n') lines++;
        }
    } else {
        while (lines < limit) {
            int c = u_getc();
            if (c < 0) break;
            u_putc(c);
            if (c == '\n') lines++;
        }
    }
    return 0;
}

int bin_tail_main(void) {
    int argc = u_argc();
    int limit = 10;
    const char *path = (const char *)0;
    int a = 1;
    if (a + 1 < argc && k_strcmp(u_argv(a), "-n") == 0) { limit = u_atoi(u_argv(a + 1)); a += 2; }
    if (a < argc) path = u_argv(a);
    int n = 0;
    if (path) {
        n = u_read_file(path, g_ubuf_a, 512);
        if (n < 0) { u_puts("tail: cannot open\n"); return 1; }
    } else {
        while (n < 511) { int c = u_getc(); if (c < 0) break; g_ubuf_a[n++] = c; }
        g_ubuf_a[n] = 0;
    }
    int total_l = 0, i;
    for (i = 0; i < n; i++) if (g_ubuf_a[i] == '\n') total_l++;
    int skip = total_l - limit;
    if (skip < 0) skip = 0;
    int cur = 0;
    for (i = 0; i < n; i++) {
        if (cur >= skip) u_putc(g_ubuf_a[i]);
        if (g_ubuf_a[i] == '\n') cur++;
    }
    return 0;
}

int bin_cp_main(void) {
    if (u_argc() < 3) { u_puts("usage: cp <src> <dst>\n"); return 1; }
    int n = u_read_file(u_argv(1), g_ubuf_a, 512);
    if (n < 0) { u_puts("cp: cannot read\n"); return 1; }
    if (u_write_file(u_argv(2), g_ubuf_a, n) < 0) { u_puts("cp: cannot write\n"); return 1; }
    return 0;
}

int bin_mv_main(void) {
    if (u_argc() < 3) { u_puts("usage: mv <old> <new>\n"); return 1; }
    if (u_rename(u_argv(1), u_argv(2)) < 0) { u_puts("mv: failed\n"); return 1; }
    return 0;
}

int bin_rm_main(void) {
    if (u_argc() < 2) { u_puts("usage: rm <path>\n"); return 1; }
    if (u_unlink(u_argv(1)) < 0) { u_puts("rm: failed\n"); return 1; }
    return 0;
}

int bin_mkdir_main(void) {
    if (u_argc() < 2) { u_puts("usage: mkdir <dir>\n"); return 1; }
    if (u_mkdir(u_argv(1)) < 0) { u_puts("mkdir: failed\n"); return 1; }
    return 0;
}

int bin_touch_main(void) {
    if (u_argc() < 2) { u_puts("usage: touch <file>\n"); return 1; }
    int fd = u_open(u_argv(1), O_WRONLY | O_CREAT);
    if (fd < 0) { u_puts("touch: failed\n"); return 1; }
    u_close(fd);
    return 0;
}

int bin_stat_main(void) {
    if (u_argc() < 2) { u_puts("usage: stat <path>\n"); return 1; }
    mstat_t st;
    if (u_stat(u_argv(1), &st) < 0) { u_puts("stat: not found\n"); return 1; }
    const char *tn = (st.type == FT_DIR) ? "dir" : (st.type == FT_BIN) ? "bin" : (st.type == FT_DEV) ? "dev" : "file";
    u_printf("path=%s ino=%d type=%s size=%d\n", u_argv(1), st.ino, tn, st.size);
    return 0;
}

int bin_hexdump_main(void) {
    if (u_argc() < 2) { u_puts("usage: hexdump <file>\n"); return 1; }
    int n = u_read_file(u_argv(1), g_ubuf_a, 512);
    if (n < 0) { u_puts("hexdump: cannot open\n"); return 1; }
    int off = 0;
    while (off < n) {
        u_puthex(off, 4); u_puts(": ");
        int k;
        for (k = 0; k < 8; k++) {
            if (off + k < n) { u_puthex(g_ubuf_a[off + k] & 255, 2); u_putc(' '); }
            else u_puts("   ");
        }
        u_puts(" |");
        for (k = 0; k < 8 && off + k < n; k++) {
            int c = g_ubuf_a[off + k];
            u_putc(u_isprint(c) ? c : '.');
        }
        u_puts("|\n");
        off += 8;
    }
    return 0;
}

int bin_diff_main(void) {
    if (u_argc() < 3) { u_puts("usage: diff <f1> <f2>\n"); return 1; }
    int n1 = u_read_file(u_argv(1), g_ubuf_a, 512);
    int n2 = u_read_file(u_argv(2), g_ubuf_b, 512);
    if (n1 < 0 || n2 < 0) { u_puts("diff: cannot open\n"); return 1; }
    int i1 = 0, i2 = 0, ln = 1, diffs = 0;
    while (i1 < n1 || i2 < n2) {
        char l1[96], l2[96];
        int k1 = 0, k2 = 0;
        while (i1 < n1 && g_ubuf_a[i1] != '\n' && k1 < 95) l1[k1++] = g_ubuf_a[i1++];
        if (i1 < n1 && g_ubuf_a[i1] == '\n') i1++;
        l1[k1] = 0;
        while (i2 < n2 && g_ubuf_b[i2] != '\n' && k2 < 95) l2[k2++] = g_ubuf_b[i2++];
        if (i2 < n2 && g_ubuf_b[i2] == '\n') i2++;
        l2[k2] = 0;
        if (k_strcmp(l1, l2) != 0) {
            u_printf("%dc%d\n< %s\n---\n> %s\n", ln, ln, l1, l2);
            diffs++;
        }
        ln++;
    }
    return diffs ? 1 : 0;
}

int bin_sort_main(void) {
    int n = 0;
    if (u_argc() > 1) {
        n = u_read_file(u_argv(1), g_ubuf_a, 512);
        if (n < 0) { u_puts("sort: cannot open\n"); return 1; }
    } else {
        while (n < 511) { int c = u_getc(); if (c < 0) break; g_ubuf_a[n++] = c; }
        g_ubuf_a[n] = 0;
    }
    char *lines[48];
    int nl = 0, i = 0;
    while (i < n && nl < 48) {
        lines[nl++] = &g_ubuf_a[i];
        while (i < n && g_ubuf_a[i] != '\n') i++;
        if (i < n) g_ubuf_a[i++] = 0;
    }
    int a, b;
    for (a = 0; a < nl; a++) {
        for (b = a + 1; b < nl; b++) {
            if (k_strcmp(lines[a], lines[b]) > 0) {
                char *t = lines[a]; lines[a] = lines[b]; lines[b] = t;
            }
        }
    }
    for (a = 0; a < nl; a++) { u_puts(lines[a]); u_putc('\n'); }
    return 0;
}

int bin_uniq_main(void) {
    int n = 0;
    if (u_argc() > 1) {
        n = u_read_file(u_argv(1), g_ubuf_a, 512);
        if (n < 0) { u_puts("uniq: cannot open\n"); return 1; }
    } else {
        while (n < 511) { int c = u_getc(); if (c < 0) break; g_ubuf_a[n++] = c; }
        g_ubuf_a[n] = 0;
    }
    char prev[96]; prev[0] = 0;
    int has_prev = 0, i = 0;
    while (i < n) {
        char cur[96]; int k = 0;
        while (i < n && g_ubuf_a[i] != '\n' && k < 95) cur[k++] = g_ubuf_a[i++];
        if (i < n && g_ubuf_a[i] == '\n') i++;
        cur[k] = 0;
        if (!has_prev || k_strcmp(prev, cur) != 0) {
            u_puts(cur); u_putc('\n');
            k_strncpy(prev, cur, 96);
            has_prev = 1;
        }
    }
    return 0;
}

int bin_echo_main(void) {
    int argc = u_argc(), i;
    for (i = 1; i < argc; i++) {
        if (i > 1) u_putc(' ');
        u_puts(u_argv(i));
    }
    u_putc('\n');
    return 0;
}

int bin_cc_main(void) {
    int argc = u_argc();
    int opt = 2, cflag = 0, i;
    const char *src = (const char *)0;
    const char *out = "a.out";
    for (i = 1; i < argc; i++) {
        char *a = u_argv(i);
        if (k_strcmp(a, "-O0") == 0) opt = 0;
        else if (k_strcmp(a, "-O1") == 0) opt = 1;
        else if (k_strcmp(a, "-O2") == 0) opt = 2;
        else if (k_strcmp(a, "-c") == 0) cflag = 1;
        else if (k_strcmp(a, "-o") == 0 && i + 1 < argc) out = u_argv(++i);
        else if (!src) src = a;
        else out = a;
    }
    if (!src) { u_puts("usage: cc [-c] [-O0|-O2] <src.c> [-o out]\n"); return 1; }
    int w = u_syscall(SYS_CC_RUN, (int)src, (int)out, opt | (cflag << 4));
    if (w < 0) { u_puts("cc: compile error\n"); return 1; }
    u_printf("cc -O%d: %s (%dw %s)\n", opt, out, w, cflag ? "MOBJ" : "MEXE");
    return 0;
}

int bin_as_main(void) {
    int argc = u_argc();
    int cflag = 0, i;
    const char *src = (const char *)0;
    const char *out = "a.out";
    for (i = 1; i < argc; i++) {
        char *a = u_argv(i);
        if (k_strcmp(a, "-c") == 0) cflag = 1;
        else if (k_strcmp(a, "-o") == 0 && i + 1 < argc) out = u_argv(++i);
        else if (!src) src = a;
        else out = a;
    }
    if (!src) { u_puts("usage: as [-c] <src.s> [-o out]\n"); return 1; }
    int w = u_syscall(SYS_AS_RUN, (int)src, (int)out, cflag);
    if (w < 0) { u_puts("as: assemble error\n"); return 1; }
    u_printf("as: %s (%dw %s)\n", out, w, cflag ? "MOBJ" : "MEXE");
    return 0;
}

int bin_ld_main(void) {
    int argc = u_argc();
    char *ins[16];
    int n_in = 0, i;
    const char *out = "a.out";
    for (i = 1; i < argc; i++) {
        char *a = u_argv(i);
        if (k_strcmp(a, "-o") == 0 && i + 1 < argc) out = u_argv(++i);
        else if (n_in < 16) ins[n_in++] = a;
    }
    if (n_in == 0) { u_puts("usage: ld <in1.mo> [in2.mo ...] -o <out>\n"); return 1; }
    int w = u_syscall(SYS_LD_RUN, (int)ins, n_in, (int)out);
    if (w < 0) { u_puts("ld: link error\n"); return 1; }
    u_printf("ld: linked %d obj -> %s (%dw MEXE)\n", n_in, out, w);
    return 0;
}

/* ---- /bin/man (Manual Page Viewer & Apropos Search) ---- */
static const char *man_alias(const char *t) {
    if (k_strcmp(t, "ls") == 0 || k_strcmp(t, "cat") == 0 || k_strcmp(t, "wc") == 0 ||
        k_strcmp(t, "grep") == 0 || k_strcmp(t, "head") == 0 || k_strcmp(t, "tail") == 0 ||
        k_strcmp(t, "cp") == 0 || k_strcmp(t, "mv") == 0 || k_strcmp(t, "rm") == 0 ||
        k_strcmp(t, "mkdir") == 0 || k_strcmp(t, "touch") == 0 || k_strcmp(t, "stat") == 0 ||
        k_strcmp(t, "hexdump") == 0 || k_strcmp(t, "diff") == 0 || k_strcmp(t, "sort") == 0 ||
        k_strcmp(t, "uniq") == 0 || k_strcmp(t, "echo") == 0) return "coreutils";
    if (k_strcmp(t, "uname") == 0 || k_strcmp(t, "dmesg") == 0 || k_strcmp(t, "df") == 0 ||
        k_strcmp(t, "free") == 0 || k_strcmp(t, "lsmem") == 0 || k_strcmp(t, "lstiles") == 0 ||
        k_strcmp(t, "ps") == 0 || k_strcmp(t, "cores") == 0 || k_strcmp(t, "preempt") == 0 ||
        k_strcmp(t, "hwbench") == 0 || k_strcmp(t, "smpbench") == 0 ||
        k_strcmp(t, "sync") == 0 || k_strcmp(t, "mount") == 0) return "sysadmin";
    if (k_strcmp(t, "read") == 0 || k_strcmp(t, "write") == 0 || k_strcmp(t, "close") == 0) return "open";
    if (k_strcmp(t, "gui") == 0) return "wm";
    if (k_strcmp(t, "ctype") == 0) return "string";
    if (k_strcmp(t, "mex2") == 0 || k_strcmp(t, "mobj") == 0) return "mexe";
    if (k_strcmp(t, "bank_alloc") == 0 || k_strcmp(t, "bank_map") == 0 || k_strcmp(t, "bank_free") == 0) return "vmm";
    return t;
}

static void man_build_path(char *out, int sec, const char *topic) {
    const char *p = "/usr/man/man";
    int k = 0;
    while (p[k]) { out[k] = p[k]; k++; }
    out[k++] = '0' + sec;
    out[k++] = '/';
    int j = 0;
    while (topic[j] && k < 56) out[k++] = topic[j++];
    out[k++] = '.';
    out[k++] = '0' + sec;
    out[k] = 0;
}

static int man_show_file(const char *path) {
    int fd = u_open(path, O_RDONLY);
    if (fd < 0) return -1;
    char buf[128];
    int n;
    while ((n = u_read(fd, buf, 128)) > 0) u_write(STDOUT_FILENO, buf, n);
    u_close(fd);
    return 0;
}

static int man_contains(const char *hay, const char *ndl) {
    int nlen = k_strlen(ndl);
    if (nlen == 0) return 1;
    int i = 0;
    while (hay[i]) {
        int j = 0;
        while (j < nlen && hay[i + j]) {
            int a = hay[i + j], b = ndl[j];
            if (a >= 'A' && a <= 'Z') a += 32;
            if (b >= 'A' && b <= 'Z') b += 32;
            if (a != b) break;
            j++;
        }
        if (j == nlen) return 1;
        i++;
    }
    return 0;
}

int bin_man_main(void) {
    int argc = u_argc();
    int secs[7];
    secs[0] = 1; secs[1] = 2; secs[2] = 3; secs[3] = 4; secs[4] = 5; secs[5] = 6; secs[6] = 8;

    if (argc < 2 || k_strcmp(u_argv(1), "-l") == 0) {
        int si;
        for (si = 0; si < 7; si++) {
            char dir[24];
            const char *p = "/usr/man/man";
            int k = 0;
            while (p[k]) { dir[k] = p[k]; k++; }
            dir[k++] = '0' + secs[si]; dir[k] = 0;
            u_printf("Section %d:", secs[si]);
            int idx = 0; char nm[20]; mstat_t st;
            while (u_readdir(dir, idx, nm, &st) >= 0) {
                u_puts(" "); u_puts(nm);
                idx++;
            }
            u_puts("\n");
        }
        return 0;
    }

    if (k_strcmp(u_argv(1), "-k") == 0 && argc >= 3) {
        const char *kw = u_argv(2);
        int si, found = 0;
        for (si = 0; si < 7; si++) {
            char dir[24];
            const char *p = "/usr/man/man";
            int k = 0;
            while (p[k]) { dir[k] = p[k]; k++; }
            dir[k++] = '0' + secs[si]; dir[k] = 0;
            int idx = 0; char nm[20]; mstat_t st;
            while (u_readdir(dir, idx, nm, &st) >= 0) {
                char fp[64];
                int a = 0, b = 0;
                while (dir[a]) { fp[a] = dir[a]; a++; }
                fp[a++] = '/';
                while (nm[b] && a < 62) fp[a++] = nm[b++];
                fp[a] = 0;
                int n = u_read_file(fp, g_ubuf_a, 255);
                if (n > 0) {
                    g_ubuf_a[n] = 0;
                    if (man_contains(g_ubuf_a, kw)) {
                        u_printf("  %s (%s)\n", nm, fp);
                        found++;
                    }
                }
                idx++;
            }
        }
        if (!found) u_printf("man: nothing appropriate for '%s'\n", kw);
        return found ? 0 : 1;
    }

    int want_sec = 0;
    const char *topic = u_argv(1);
    if (argc >= 3 && topic[0] >= '1' && topic[0] <= '8' && topic[1] == 0) {
        want_sec = topic[0] - '0';
        topic = u_argv(2);
    }
    const char *resolved = man_alias(topic);

    char path[64];
    if (want_sec > 0) {
        man_build_path(path, want_sec, topic);
        if (man_show_file(path) == 0) return 0;
        if (resolved != topic) {
            man_build_path(path, want_sec, resolved);
            if (man_show_file(path) == 0) return 0;
        }
        u_printf("man: no entry for %s in section %d\n", topic, want_sec);
        return 1;
    }

    int si;
    for (si = 0; si < 7; si++) {
        man_build_path(path, secs[si], topic);
        if (man_show_file(path) == 0) return 0;
    }
    if (resolved != topic) {
        for (si = 0; si < 7; si++) {
            man_build_path(path, secs[si], resolved);
            if (man_show_file(path) == 0) return 0;
        }
    }
    u_printf("man: no manual entry for '%s' (try `man -l` or `man -k <word>`)\n", topic);
    return 1;
}

/* ---- /bin/lshw (Hardware Topology & Resource Provisioning Inspector) ---- */
int bin_lshw_main(void) {
    hwinfo_t hw;
    if (u_hwinfo(&hw) < 0) { u_puts("lshw: SYS_SYSINFO failed\n"); return 1; }
    u_printf("MAYN SoC Hardware Topology (MAYN%d)\n", hw.arch_bits);
    u_printf("  CPU Cores  : %d (LRAM=%dKw/core)\n", hw.n_cores, hw.lram_words >> 10);
    if (hw.shram_words >= 1048576) {
        u_printf("  Shared RAM : %dMw (%d words)\n", hw.shram_words >> 20, hw.shram_words);
    } else {
        u_printf("  Shared RAM : %dKw (%d words)\n", hw.shram_words >> 10, hw.shram_words);
    }
    u_printf("  Compute    : %d DIV (%d busy)  %d FPU (%d busy)  %d XALU (%d busy)\n",
             hw.n_divs, hw.busy_divs, hw.n_fpus, hw.busy_fpus, hw.n_xalus, hw.busy_xalus);
    u_printf("  I/O & Sync : %d Mailboxes  %d UARTs  %d Block Disks  DMA=%s\n",
             hw.n_mailboxes, hw.n_uarts, hw.n_blks, hw.has_dma ? "yes" : "no");
    u_printf("  Graphics   : Display=%s (%dx%d)  PS/2=%s\n",
             hw.has_fb ? "yes" : "no", hw.fb_w, hw.fb_h, hw.has_ps2 ? "yes" : "no");
    u_printf("  Storage    : MFS3 %d/%d blocks (%dKw)\n",
             hw.mfs_used_blks, hw.mfs_total_blks, hw.mfs_total_blks >> 2);
    return 0;
}
