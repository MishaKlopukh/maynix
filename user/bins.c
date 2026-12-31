/* ============================================================================
 * MAYNIX Userspace /bin/* Utilities (user/bins.c)
 *   Pure userspace implementations using ONLY `include/libc/*` syscalls!
 *   Installed as real FT_BIN executables in `/bin/` on the filesystem and
 *   executed by `sh` via PATH lookup + `mexe_exec_argv(ino, argc, argv)`.
 * ============================================================================ */

#include "../include/libc/stdio.h"
#include "../include/libc/unistd.h"
#include "../include/libc/stdlib.h"
#include "../include/libc/string.h"
#include "../include/libc/ctype.h"

#define UBUF_CAP 4096
#if defined(CMD_CAT) || defined(CMD_WC) || defined(CMD_GREP) || defined(CMD_HEAD) || \
    defined(CMD_TAIL) || defined(CMD_CP) || defined(CMD_HEXDUMP) || defined(CMD_DIFF) || \
    defined(CMD_SORT) || defined(CMD_UNIQ) || defined(CMD_MAN) || defined(CMD_TROFF)
static char g_ubuf_a[UBUF_CAP];
#endif
#if defined(CMD_MAN) || defined(CMD_TROFF)
#ifdef CMD_MAN
static int troff_paging;
static int troff_page_lines;
static int troff_page_rows;
static int troff_stop;
static void troff_output(int c) {
    if (troff_stop) return;
    u_putc(c);
    if (troff_paging && c == '\n' && ++troff_page_lines >= troff_page_rows - 1) {
        int key;
        u_puts("\033[7m-- More --  Space: page  Enter: line  q: quit\033[0m");
        key = u_getc();
        u_putc('\r'); u_puts("\033[0m                                                        \r");
        if (key == 'q' || key == 'Q' || key < 0) { troff_stop = 1; return; }
        troff_page_lines = (key == '\r' || key == '\n') ? troff_page_rows - 2 : 0;
    }
}
#else
static int troff_paging;
#define troff_output(c) u_putc(c)
#endif

static void troff_format(const char *src, int len) {
    char line[512];
    int pos = 0, used = 0, fill = 1, blank = 0;
    while (pos < len) {
        int n = 0, i;
        while (pos < len && src[pos] != '\n' && n < 510) line[n++] = src[pos++];
        while (pos < len && src[pos] != '\n') pos++;
        if (pos < len) pos++;
        line[n] = 0; i = 0;
        while (line[i] == ' ' || line[i] == '\t') i++;
        if (line[i] == '.' || line[i] == '\'') {
            int c = i + 1; while (line[c] == ' ' || line[c] == '\t') c++;
            if ((line[c] == 'T' && line[c+1] == 'H') || (line[c] == 'S' && line[c+1] == 'H')) {
                if (used) troff_output('\n'); used = 0; if (blank) troff_output('\n'); blank = 0;
                if (line[c] == 'T' && line[c+1] == 'H') {
                    troff_output('\n');
                    if (troff_paging) u_puts("\033[1;36m");
                    c += 2; while (line[c] == ' ') c++;
                    while (line[c] && line[c] != ' ') troff_output(line[c++]);
                    troff_output('('); while (line[c] == ' ') c++;
                    while (line[c]) troff_output(line[c++]);
                    troff_output(')');
                    if (troff_paging) u_puts("\033[0m");
                    troff_output('\n');
                } else {
                    troff_output('\n');
                    if (troff_paging) u_puts("\033[1;33m");
                    c += 2; while (line[c] == ' ') c++;
                    while (line[c]) troff_output(line[c++]);
                    if (troff_paging) u_puts("\033[0m");
                    troff_output('\n');
                }
                fill = 1;
            } else if (line[c] == 'P' && line[c+1] == 'P') {
                if (used) troff_output('\n'); used = 0; if (blank) troff_output('\n'); blank = 0; fill = 1;
            } else if (line[c] == 'B' && line[c+1] == 'R') {
                if (used) troff_output('\n'); used = 0; fill = 0;
            } else if (line[c] == 'n' && line[c+1] == 'f') fill = 0;
            else if (line[c] == 'f' && line[c+1] == 'i') fill = 1;
            else if ((line[c] == 'B' || line[c] == 'I') && (line[c+1] == ' ' || line[c+1] == 0)) {
                c++; while (line[c] == ' ') c++;
                while (line[c]) { if (line[c] != '\\') troff_output(line[c]); c++; }
                troff_output('\n'); used = 0;
            }
            continue;
        }
        if (!n) { if (used) blank = 1; continue; }
        if (blank && used) { troff_output('\n'); used = 0; } blank = 0;
        if (!fill) {
            for (i = 0; i < 4; i++) troff_output(' ');
            for (i = 0; i < n; i++) troff_output(line[i]);
            troff_output('\n');
        }
        else {
            i = 0;
            while (i < n) {
                while (line[i] == ' ' || line[i] == '\t') i++;
                if (i >= n) break;
                if (used) { troff_output(' '); used++; }
                while (i < n && line[i] != ' ' && line[i] != '\t') { troff_output(line[i++]); used++; }
                if (used >= 76) { troff_output('\n'); used = 0; }
            }
            if (used) { troff_output('\n'); used = 0; }
        }
    }
    if (used) troff_output('\n');
}
#endif
#ifdef CMD_DIFF
static char g_ubuf_b[UBUF_CAP];
#endif

#ifdef CMD_LS
static char ls_type_char(int t) {
    if (t == FT_DIR)     return 'd';
    if (t == FT_BIN)     return 'x';
    if (t == FT_DEV)     return 'c';
    if (t == FT_SYMLINK) return 'l';
    if (t == FT_FIFO)    return 'p';
    return '-';
}

static void ls_print_mode(int mode) {
    u_putc((mode & 0400) ? 'r' : '-');
    u_putc((mode & 0200) ? 'w' : '-');
    u_putc((mode & 0100) ? 'x' : '-');
    u_putc((mode & 0040) ? 'r' : '-');
    u_putc((mode & 0020) ? 'w' : '-');
    u_putc((mode & 0010) ? 'x' : '-');
    u_putc((mode & 0004) ? 'r' : '-');
    u_putc((mode & 0002) ? 'w' : '-');
    u_putc((mode & 0001) ? 'x' : '-');
}

int main(void) {
    int argc = u_argc();
    int long_fmt = 0;
    const char *path = "";
    int a;
    for (a = 1; a < argc; a++) {
        const char *arg = u_argv(a);
        if (k_strcmp(arg, "-l") == 0) long_fmt = 1;
        else path = arg;
    }
    char name[20];
    mstat_t st;
    int idx = 0;
    while (u_readdir(path, idx, name, &st) >= 0) {
        char full[128];
        if (path[0]) {
            int p = 0, j = 0;
            while (path[j] && p < 100) full[p++] = path[j++];
            if (p > 0 && full[p - 1] != '/') full[p++] = '/';
            j = 0;
            while (name[j] && p < 126) full[p++] = name[j++];
            full[p] = 0;
        } else {
            k_strncpy(full, name, 128);
        }
        if (long_fmt) {
            mstat_t lst;
            if (lstat(full, &lst) == 0) st = lst;
            u_putc(ls_type_char(st.type));
            ls_print_mode(st.mode);
            u_putc(' ');
            u_putint(st.uid); u_putc(':'); u_putint(st.gid);
            u_putc('\t');
            u_putint(st.size);
            u_putc('\t');
            u_puts(name);
            if (st.type == FT_DIR) u_putc('/');
            else if (st.type == FT_SYMLINK) {
                char tgt[128];
                if (readlink(full, tgt, 128) >= 0) { u_puts(" -> "); u_puts(tgt); }
            }
            u_putc('\n');
        } else {
            u_putc(ls_type_char(st.type));
            u_putc(' ');
            u_putint(st.size);
            u_putc('\t');
            u_puts(name);
            if (st.type == FT_DIR) u_putc('/');
            u_putc('\n');
        }
        idx++;
    }
    return 0;
}
#endif

#ifdef CMD_CAT
int main(void) {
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
        int n = u_read_file(u_argv(a), g_ubuf_a, UBUF_CAP);
        if (n < 0) { u_puts("cat: cannot open "); u_puts(u_argv(a)); u_putc('\n'); return 1; }
        u_write(STDOUT_FILENO, g_ubuf_a, n);
    }
    return 0;
}
#endif

#ifdef CMD_WC
int main(void) {
    int argc = u_argc();
    int lines = 0, words = 0, chars = 0, in_w = 0;
    if (argc > 1) {
        int n = u_read_file(u_argv(1), g_ubuf_a, UBUF_CAP);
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
#endif

#ifdef CMD_GREP
int main(void) {
    int argc = u_argc();
    if (argc < 2) { u_puts("usage: grep <pat> [file]\n"); return 1; }
    const char *pat = u_argv(1);
    char line[128];
    int lpos = 0;
    if (argc > 2) {
        int n = u_read_file(u_argv(2), g_ubuf_a, UBUF_CAP);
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
#endif

#ifdef CMD_HEAD
int main(void) {
    int argc = u_argc();
    int limit = 10;
    const char *path = (const char *)0;
    int a = 1;
    if (a + 1 < argc && k_strcmp(u_argv(a), "-n") == 0) { limit = u_atoi(u_argv(a + 1)); a += 2; }
    if (a < argc) path = u_argv(a);
    int lines = 0;
    if (path) {
        int n = u_read_file(path, g_ubuf_a, UBUF_CAP);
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
#endif

#ifdef CMD_TAIL
int main(void) {
    int argc = u_argc();
    int limit = 10;
    const char *path = (const char *)0;
    int a = 1;
    if (a + 1 < argc && k_strcmp(u_argv(a), "-n") == 0) { limit = u_atoi(u_argv(a + 1)); a += 2; }
    if (a < argc) path = u_argv(a);
    int n = 0;
    if (path) {
        n = u_read_file(path, g_ubuf_a, UBUF_CAP);
        if (n < 0) { u_puts("tail: cannot open\n"); return 1; }
    } else {
        while (n < UBUF_CAP - 1) { int c = u_getc(); if (c < 0) break; g_ubuf_a[n++] = c; }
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
#endif

#ifdef CMD_CP
int main(void) {
    if (u_argc() < 3) { u_puts("usage: cp <src> <dst>\n"); return 1; }
    int n = u_read_file(u_argv(1), g_ubuf_a, UBUF_CAP);
    if (n < 0) { u_puts("cp: cannot read\n"); return 1; }
    if (u_write_file(u_argv(2), g_ubuf_a, n) < 0) { u_puts("cp: cannot write\n"); return 1; }
    return 0;
}
#endif

#ifdef CMD_MV
int main(void) {
    if (u_argc() < 3) { u_puts("usage: mv <old> <new>\n"); return 1; }
    if (u_rename(u_argv(1), u_argv(2)) < 0) { u_puts("mv: failed\n"); return 1; }
    return 0;
}
#endif

#ifdef CMD_RM
int main(void) {
    if (u_argc() < 2) { u_puts("usage: rm <path>\n"); return 1; }
    if (u_unlink(u_argv(1)) < 0) { u_puts("rm: failed\n"); return 1; }
    return 0;
}
#endif

#ifdef CMD_MKDIR
int main(void) {
    if (u_argc() < 2) { u_puts("usage: mkdir <dir>\n"); return 1; }
    if (u_mkdir(u_argv(1)) < 0) { u_puts("mkdir: failed\n"); return 1; }
    return 0;
}
#endif

#ifdef CMD_TOUCH
int main(void) {
    if (u_argc() < 2) { u_puts("usage: touch <file>\n"); return 1; }
    int fd = u_open(u_argv(1), O_WRONLY | O_CREAT);
    if (fd < 0) { u_puts("touch: failed\n"); return 1; }
    u_close(fd);
    return 0;
}
#endif

#ifdef CMD_STAT
static void print_octal(int v) {
    char buf[16];
    int n = 0;
    if (v == 0) { u_putc('0'); return; }
    while (v > 0 && n < 15) {
        buf[n++] = '0' + (v & 7);
        v = (v >> 3) & 0x1FFFFFFF;
    }
    u_putc('0');
    while (n > 0) u_putc(buf[--n]);
}

int main(void) {
    int argc = u_argc();
    int follow = 0;
    const char *path = (const char *)0;
    int a;
    for (a = 1; a < argc; a++) {
        const char *arg = u_argv(a);
        if (k_strcmp(arg, "-L") == 0) follow = 1;
        else path = arg;
    }
    if (!path) { u_puts("usage: stat [-L] <path>\n"); return 1; }
    mstat_t st;
    int r = follow ? u_stat(path, &st) : lstat(path, &st);
    if (r < 0) { u_puts("stat: not found\n"); return 1; }
    const char *tn = (st.type == FT_DIR) ? "dir"
                   : (st.type == FT_BIN) ? "bin"
                   : (st.type == FT_DEV) ? "dev"
                   : (st.type == FT_SYMLINK) ? "symlink"
                   : (st.type == FT_FIFO) ? "fifo"
                   : "file";
    u_printf("path=%s ino=%d type=%s mode=", path, st.ino, tn);
    print_octal(st.mode);
    u_printf(" uid=%d gid=%d size=%d", st.uid, st.gid, st.size);
    if (st.type == FT_SYMLINK) {
        char tgt[128];
        if (readlink(path, tgt, 128) >= 0) { u_puts(" -> "); u_puts(tgt); }
    }
    u_putc('\n');
    return 0;
}
#endif

#ifdef CMD_CHMOD
int main(void) {
    if (u_argc() < 3) { u_puts("usage: chmod <octal> <path>\n"); return 1; }
    const char *ms = u_argv(1);
    int mode = 0, i = 0;
    while (ms[i]) {
        if (ms[i] < '0' || ms[i] > '7') { u_puts("chmod: bad mode\n"); return 1; }
        mode = (mode << 3) | (ms[i] - '0');
        i++;
    }
    if (chmod(u_argv(2), mode) < 0) { u_puts("chmod: failed\n"); return 1; }
    return 0;
}
#endif

#ifdef CMD_LN
int main(void) {
    if (u_argc() < 4 || k_strcmp(u_argv(1), "-s") != 0) {
        u_puts("usage: ln -s <target> <link>\n");
        return 1;
    }
    if (symlink(u_argv(2), u_argv(3)) < 0) { u_puts("ln: failed\n"); return 1; }
    return 0;
}
#endif

#ifdef CMD_MKFIFO
int main(void) {
    if (u_argc() < 2) { u_puts("usage: mkfifo <path>\n"); return 1; }
    if (mkfifo(u_argv(1)) < 0) { u_puts("mkfifo: failed\n"); return 1; }
    return 0;
}
#endif

#ifdef CMD_FSCK
int main(void) {
    int repair = 0;
    if (u_argc() > 1 && k_strcmp(u_argv(1), "-y") == 0) repair = 1;
    fsck_info_t info;
    int rc = fsctl(repair ? FSCTL_FSCK_REPAIR : FSCTL_FSCK_CHECK, (int)&info, 0);
    if (info.clean) {
        u_printf("fsck: clean (inodes=%d blocks=%d)\n", info.inodes_used, info.blocks_used);
        return 0;
    }
    u_printf("fsck: dirty sb_bad=%d bad_ptrs=%d dup_blks=%d orphans=%d bmp_fixes=%d inodes=%d blocks=%d\n",
             info.sb_bad, info.bad_ptrs, info.dup_blks, info.orphans, info.bmp_fixes,
             info.inodes_used, info.blocks_used);
    return rc ? 1 : 0;
}
#endif

#ifdef CMD_HEXDUMP
int main(void) {
    if (u_argc() < 2) { u_puts("usage: hexdump <file>\n"); return 1; }
    int n = u_read_file(u_argv(1), g_ubuf_a, UBUF_CAP);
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
#endif

#ifdef CMD_DIFF
int main(void) {
    if (u_argc() < 3) { u_puts("usage: diff <f1> <f2>\n"); return 1; }
    int n1 = u_read_file(u_argv(1), g_ubuf_a, UBUF_CAP);
    int n2 = u_read_file(u_argv(2), g_ubuf_b, UBUF_CAP);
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
#endif

#ifdef CMD_SORT
int main(void) {
    int n = 0;
    if (u_argc() > 1) {
        n = u_read_file(u_argv(1), g_ubuf_a, UBUF_CAP);
        if (n < 0) { u_puts("sort: cannot open\n"); return 1; }
    } else {
        while (n < UBUF_CAP - 1) { int c = u_getc(); if (c < 0) break; g_ubuf_a[n++] = c; }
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
#endif

#ifdef CMD_UNIQ
int main(void) {
    int n = 0;
    if (u_argc() > 1) {
        n = u_read_file(u_argv(1), g_ubuf_a, UBUF_CAP);
        if (n < 0) { u_puts("uniq: cannot open\n"); return 1; }
    } else {
        while (n < UBUF_CAP - 1) { int c = u_getc(); if (c < 0) break; g_ubuf_a[n++] = c; }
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
#endif

#ifdef CMD_ECHO
int main(void) {
    int argc = u_argc(), i;
    for (i = 1; i < argc; i++) {
        if (i > 1) u_putc(' ');
        u_puts(u_argv(i));
    }
    u_putc('\n');
    return 0;
}
#endif

/* ---- /bin/man (Manual Page Viewer & Apropos Search) ---- */
#ifdef CMD_MAN
static int man_in_group(const char *topic, const char *names) {
    int i = 0;
    while (names[i]) {
        int j = 0;
        while (names[i + j] && names[i + j] != ' ' && topic[j] &&
               names[i + j] == topic[j]) j++;
        if (!topic[j] && (!names[i + j] || names[i + j] == ' ')) return 1;
        while (names[i] && names[i] != ' ') i++;
        if (names[i]) i++;
    }
    return 0;
}

static const char *man_alias(const char *t, int section) {
    if ((!section || section == 1) &&
        man_in_group(t, "ls cat wc grep head tail cp mv rm mkdir touch stat hexdump diff sort uniq echo")) return "coreutils";
    if ((!section || section == 8) &&
        man_in_group(t, "uname dmesg df free lsmem lstiles ps cores preempt hwbench smpbench schedtest sync mount")) return "sysadmin";
    if ((!section || section == 1) &&
        man_in_group(t, "gui")) return "wm";
    if ((!section || section == 1) &&
        man_in_group(t, "cd pwd echo printf export unset env set local shift return break continue exit true false : test [ eval source . alias unalias type which read jobs wait kill history help sync mount uptime halt poweroff")) return "builtins";
    if ((!section || section == 2) &&
        man_in_group(t, "read write close")) return "open";
    if ((!section || section == 2) &&
        man_in_group(t, "spawn waitpid wait kill proc_info exit signal")) return "process";
    if ((!section || section == 2) &&
        man_in_group(t, "bank_alloc bank_free bank_map")) return "vmm";
    if ((!section || section == 2) &&
        man_in_group(t, "gfx_sys")) return "gfx";
    if ((!section || section == 5) &&
        man_in_group(t, "mex2 mxr2 mobj")) return "mexe";
    if ((!section || section == 3) &&
        man_in_group(t, "errno strerror perror")) return "errno";
    if ((!section || section == 3) &&
        man_in_group(t, "va_start va_arg va_copy va_end va_list")) return "stdarg";
    if ((!section || section == 3) &&
        man_in_group(t, "isatty tty_ctl")) return "tty";
    if ((!section || section == 3) &&
        man_in_group(t, "openpty pty_set_size pty_get_size pty_avail")) return "pty";
    if ((!section || section == 3) &&
        man_in_group(t, "hwinfo res_req res_rel kstat dma_bank_fill dma_bank_copy fpu_op thread_spawn thread_run smp_job_spawn smp_job_wait u_ticks u_sdiv u_smod u_hwinfo u_res_req u_res_rel")) return "hardware";
    if ((!section || section == 3) &&
        man_in_group(t, "malloc calloc realloc free strdup strndup u_malloc u_calloc u_free")) return "malloc";
    if ((!section || section == 3) &&
        man_in_group(t, "getenv setenv unsetenv env_at")) return "environ";
    if ((!section || section == 3) &&
        man_in_group(t, "syscall open close read write lseek dup dup2 pipe unlink mkdir chdir rename stat readdir_at getcwd getpid usleep sync spawn waitpid kill proc_info sys_halt mount_fs exit bank_alloc bank_free bank_map u_argc u_argv wait u_syscall u_open u_close u_read u_write u_lseek u_dup u_dup2 u_pipe u_unlink u_mkdir u_chdir u_rename u_stat u_readdir u_getcwd u_getpid u_sleep_cyc u_sync u_bank_alloc u_bank_free u_bank_map")) return "unistd";
    if ((!section || section == 3) &&
        man_in_group(t, "putchar puts getchar printf dprintf snprintf u_putint u_puthex u_read_file u_write_file u_putc u_puts u_getc u_printf u_snprintf")) return "stdio";
    if ((!section || section == 3) &&
        man_in_group(t, "atoi strtol itoa abs srand rand u_min u_max u_atoi u_strtol u_itoa u_abs u_srand u_rand")) return "stdlib";
    if ((!section || section == 3) &&
        man_in_group(t, "strlen strcmp strncmp strcpy strncpy strcat strncat strchr strrchr strstr memcpy memmove memset memcmp k_isspace k_isdigit k_isalpha k_isalnum k_atoi isspace isdigit isupper islower isalpha isalnum isxdigit isprint ispunct toupper tolower ctype k_strlen k_strcmp k_strncmp k_strcpy k_strncpy k_strcat k_strncat k_strchr k_strrchr k_strstr k_memcpy k_memmove k_memset k_memcmp u_isspace u_isdigit u_isupper u_islower u_isalpha u_isalnum u_isxdigit u_isprint u_ispunct u_toupper u_tolower")) return "string";
    if ((!section || section == 3) &&
        man_in_group(t, "readdir closedir opendir")) return "dirent";
    if ((!section || section == 3) &&
        man_in_group(t, "fnmatch")) return "fnmatch";
    if ((!section || section == 3) &&
        man_in_group(t, "rgb gfx_clear gfx_rect gfx_box gfx_text gfx_char gfx_int gfx_present gfx_width gfx_height gfx_set_mode ps2_count ps2_pop ps2_wait ev_type ev_key ev_mx ev_my rng_next rng_seed rng_mod delay_cyc")) return "gfx";
    if ((!section || section == 3) &&
        man_in_group(t, "wm_create wm_destroy wm_set_title wm_panel_reset wm_panel_add wm_begin_draw wm_end_draw wm_width wm_height wm_wait_event wm_poll_event wm_clear wm_rect wm_box wm_text wm_char wm_int")) return "wm";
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
    int n = u_read(fd, g_ubuf_a, UBUF_CAP - 1);
    if (n > 0) {
        troff_paging = isatty(STDIN_FILENO) && isatty(STDOUT_FILENO);
        troff_page_lines = 0; troff_stop = 0; troff_page_rows = 24;
        if (troff_paging) {
            int sz = tty_ctl(2, 0), rows = (sz >> 16) & 0xFFFF;
            if (rows >= 5 && rows < 200) troff_page_rows = rows;
            tty_ctl(1, 1);
        }
        troff_format(g_ubuf_a, n);
        if (troff_paging) tty_ctl(1, 0);
        troff_paging = 0;
    }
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

int main(void) {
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
    const char *resolved = man_alias(topic, want_sec);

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
#endif

/* ---- /bin/troff (small text formatter) ---- */
#ifdef CMD_TROFF
int main(void) {
    int argc = u_argc(), fd = STDIN_FILENO, n;
    if (argc > 1) { fd = u_open(u_argv(1), O_RDONLY); if (fd < 0) { u_printf("troff: cannot open %s\n", u_argv(1)); return 1; } }
    n = u_read(fd, g_ubuf_a, UBUF_CAP - 1);
    if (n > 0) troff_format(g_ubuf_a, n);
    if (fd != STDIN_FILENO) u_close(fd);
    return n < 0 ? 1 : 0;
}
#endif

/* ---- /bin/lshw (Hardware Topology & Resource Provisioning Inspector) ---- */
#ifdef CMD_LSHW
int main(void) {
    hwinfo_t hw;
    if (u_hwinfo(&hw) < 0) { u_puts("lshw: SYS_SYSINFO failed\n"); return 1; }
    u_printf("MAYN SoC Hardware Topology (MAYN%d)\n", hw.arch_bits);
    u_printf("  CPU Cores  : %d (LRAM=%dKw/core)\n", hw.n_cores, hw.lram_words >> 10);
    if (hw.shram_words >= 1048576) {
        u_printf("  Shared RAM : %dMw (%d words)\n", hw.shram_words >> 20, hw.shram_words);
    } else {
        u_printf("  Shared RAM : %dKw (%d words)\n", hw.shram_words >> 10, hw.shram_words);
    }
    u_printf("  Compute    : %d DIV (%d busy)  %d FPU (%d busy)  %d XALU (%d busy)  %d BITOP (%d busy)\n",
             hw.n_divs, hw.busy_divs, hw.n_fpus, hw.busy_fpus, hw.n_xalus, hw.busy_xalus,
             hw.n_bitops, hw.busy_bitops);
    u_printf("  I/O & Sync : %d Mailboxes  %d UARTs  %d Block Disks  %d DMA (%d busy)\n",
             hw.n_mailboxes, hw.n_uarts, hw.n_blks, hw.has_dma, hw.busy_dmas);
    u_printf("  Graphics   : Display=%s (%dx%d)  PS/2=%s\n",
             hw.has_fb ? "yes" : "no", hw.fb_w, hw.fb_h, hw.has_ps2 ? "yes" : "no");
    u_printf("  Network    : Ethernet=%s (Tile 0xC00)\n",
             hw.has_eth ? "yes" : "no");
    u_printf("  Storage    : MFS3 %d/%d blocks (%dKw)\n",
             hw.mfs_used_blks, hw.mfs_total_blks, hw.mfs_total_blks >> 2);
    return 0;
}
#endif
