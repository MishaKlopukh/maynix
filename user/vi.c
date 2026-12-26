/* ============================================================================
 * MAYNIX CLI vi-like Modal Text Editor (/bin/vi, user/vi.c)
 *   Pure userspace editor using ONLY `include/libc/*` syscalls!
 *   Modes:
 *     NORMAL  : h/j/k/l movement, 0/$, g/G, i/a/o insert, x del-char, dd del-line, : cmd
 *     INSERT  : typing, Backspace, Enter, ESC -> NORMAL
 *     COMMAND : :w [file], :q, :wq, :q!
 * ============================================================================ */

#include "bins.h"
#include "../include/libc/stdio.h"
#include "../include/libc/unistd.h"
#include "../include/libc/string.h"
#include "../include/libc/ctype.h"

#define VI_MAX_LINES 24
#define VI_LINE_CAP  48

static char *g_vi_lines;
static int   g_vi_nlines;
static int   g_vi_row;
static int   g_vi_col;
static int   g_vi_mode; /* 0=NORMAL, 1=INSERT, 2=COMMAND */
static char  g_vi_path[48];
static char  g_vi_cmd[48];
static int   g_vi_cmd_len;
static char  g_vi_msg[48];
static char *g_vi_raw;

static char *vi_line(int r) {
    return &g_vi_lines[r * VI_LINE_CAP];
}

static void vi_load(const char *path) {
    int i;
    for (i = 0; i < VI_MAX_LINES * VI_LINE_CAP; i++) g_vi_lines[i] = 0;
    g_vi_nlines = 1;
    g_vi_row = 0;
    g_vi_col = 0;
    if (!path || !path[0]) { g_vi_path[0] = 0; return; }
    k_strncpy(g_vi_path, path, 48);
    int n = u_read_file(path, g_vi_raw, 512);
    if (n <= 0) return;
    int r = 0, c = 0;
    for (i = 0; i < n && r < VI_MAX_LINES; i++) {
        if (g_vi_raw[i] == '\n') {
            vi_line(r)[c] = 0;
            r++; c = 0;
        } else if (c < VI_LINE_CAP - 1) {
            vi_line(r)[c++] = g_vi_raw[i];
        }
    }
    if (r < VI_MAX_LINES) vi_line(r)[c] = 0;
    g_vi_nlines = (c > 0 || r == 0) ? (r + 1) : r;
    if (g_vi_nlines < 1) g_vi_nlines = 1;
    if (g_vi_nlines > VI_MAX_LINES) g_vi_nlines = VI_MAX_LINES;
}

static int vi_save(const char *path) {
    if (!path || !path[0]) { k_strncpy(g_vi_msg, "E: no filename", 48); return -1; }
    int pos = 0, r, c;
    for (r = 0; r < g_vi_nlines && pos < 510; r++) {
        char *ln = vi_line(r);
        for (c = 0; ln[c] && pos < 510; c++) g_vi_raw[pos++] = ln[c];
        if (pos < 511) g_vi_raw[pos++] = '\n';
    }
    g_vi_raw[pos] = 0;
    if (u_write_file(path, g_vi_raw, pos) < 0) {
        k_strncpy(g_vi_msg, "E: write failed", 48);
        return -1;
    }
    k_strncpy(g_vi_path, path, 48);
    k_strncpy(g_vi_msg, "written", 48);
    return 0;
}

static void vi_clamp_col(void) {
    int len = k_strlen(vi_line(g_vi_row));
    int maxc = (g_vi_mode == 1) ? len : (len > 0 ? len - 1 : 0);
    if (g_vi_col > maxc) g_vi_col = maxc;
    if (g_vi_col < 0) g_vi_col = 0;
}

static void vi_insert_char(int ch) {
    char *ln = vi_line(g_vi_row);
    int len = k_strlen(ln);
    if (len >= VI_LINE_CAP - 1) return;
    int i;
    for (i = len; i >= g_vi_col; i--) ln[i + 1] = ln[i];
    ln[g_vi_col++] = ch;
}

static void vi_delete_char(int col) {
    char *ln = vi_line(g_vi_row);
    int len = k_strlen(ln);
    if (col < 0 || col >= len) return;
    int i;
    for (i = col; i < len; i++) ln[i] = ln[i + 1];
}

static void vi_split_line(void) {
    if (g_vi_nlines >= VI_MAX_LINES) return;
    int r;
    for (r = g_vi_nlines; r > g_vi_row + 1; r--) {
        k_strncpy(vi_line(r), vi_line(r - 1), VI_LINE_CAP);
    }
    char *cur = vi_line(g_vi_row);
    k_strncpy(vi_line(g_vi_row + 1), &cur[g_vi_col], VI_LINE_CAP);
    cur[g_vi_col] = 0;
    g_vi_nlines++;
    g_vi_row++;
    g_vi_col = 0;
}

static void vi_delete_line(void) {
    if (g_vi_nlines <= 1) { vi_line(0)[0] = 0; g_vi_row = 0; g_vi_col = 0; return; }
    int r;
    for (r = g_vi_row; r < g_vi_nlines - 1; r++) {
        k_strncpy(vi_line(r), vi_line(r + 1), VI_LINE_CAP);
    }
    g_vi_nlines--;
    if (g_vi_row >= g_vi_nlines) g_vi_row = g_vi_nlines - 1;
    vi_clamp_col();
}

int bin_vi_main(void) {
    int vi_bank = u_bank_alloc();
    if (vi_bank < 0) return 1;
    int vi_base = u_bank_map(1, vi_bank);
    g_vi_lines = (char *)vi_base;
    g_vi_raw   = (char *)(vi_base + VI_MAX_LINES * VI_LINE_CAP);

    int argc = u_argc();
    vi_load((argc > 1) ? u_argv(1) : "/tmp/untitled.txt");
    g_vi_mode = 0;
    g_vi_msg[0] = 0;
    int prev_d = 0;

    while (1) {
        int c = u_getc();
        if (c < 0) break;

        if (g_vi_mode == 0) { /* NORMAL */
            if (c == 'h') { if (g_vi_col > 0) g_vi_col--; prev_d = 0; }
            else if (c == 'l') { g_vi_col++; vi_clamp_col(); prev_d = 0; }
            else if (c == 'j') { if (g_vi_row + 1 < g_vi_nlines) g_vi_row++; vi_clamp_col(); prev_d = 0; }
            else if (c == 'k') { if (g_vi_row > 0) g_vi_row--; vi_clamp_col(); prev_d = 0; }
            else if (c == '0') { g_vi_col = 0; prev_d = 0; }
            else if (c == '$') { g_vi_col = k_strlen(vi_line(g_vi_row)); vi_clamp_col(); prev_d = 0; }
            else if (c == 'g') { g_vi_row = 0; vi_clamp_col(); prev_d = 0; }
            else if (c == 'G') { g_vi_row = g_vi_nlines - 1; vi_clamp_col(); prev_d = 0; }
            else if (c == 'i') { g_vi_mode = 1; prev_d = 0; }
            else if (c == 'a') { if (vi_line(g_vi_row)[g_vi_col]) g_vi_col++; g_vi_mode = 1; prev_d = 0; }
            else if (c == 'o') { g_vi_col = k_strlen(vi_line(g_vi_row)); vi_split_line(); g_vi_mode = 1; prev_d = 0; }
            else if (c == 'x') { vi_delete_char(g_vi_col); vi_clamp_col(); prev_d = 0; }
            else if (c == 'd') {
                if (prev_d) { vi_delete_line(); prev_d = 0; }
                else prev_d = 1;
            }
            else if (c == ':') { g_vi_mode = 2; g_vi_cmd_len = 0; g_vi_cmd[0] = 0; prev_d = 0; }
            else prev_d = 0;
        } else if (g_vi_mode == 1) { /* INSERT */
            if (c == 27) { /* ESC */
                g_vi_mode = 0;
                if (g_vi_col > 0) g_vi_col--;
                vi_clamp_col();
            } else if (c == '\n' || c == '\r') {
                vi_split_line();
            } else if (c == 8 || c == 127) {
                if (g_vi_col > 0) { g_vi_col--; vi_delete_char(g_vi_col); }
            } else if (u_isprint(c)) {
                vi_insert_char(c);
            }
        } else { /* COMMAND (:) */
            if (c == 27) { g_vi_mode = 0; }
            else if (c == '\n' || c == '\r') {
                g_vi_cmd[g_vi_cmd_len] = 0;
                g_vi_mode = 0;
                if (k_strcmp(g_vi_cmd, "q") == 0 || k_strcmp(g_vi_cmd, "q!") == 0) break;
                if (k_strcmp(g_vi_cmd, "w") == 0) { vi_save(g_vi_path); }
                else if (k_strncmp(g_vi_cmd, "w ", 2) == 0) { vi_save(&g_vi_cmd[2]); }
                else if (k_strcmp(g_vi_cmd, "wq") == 0) { vi_save(g_vi_path); break; }
            } else if (c == 8 || c == 127) {
                if (g_vi_cmd_len > 0) g_vi_cmd_len--;
            } else if (u_isprint(c) && g_vi_cmd_len < 47) {
                g_vi_cmd[g_vi_cmd_len++] = c;
            }
        }
    }
    u_printf("vi: %s (%d lines) %s\n", g_vi_path, g_vi_nlines, g_vi_msg);
    u_bank_free(vi_bank);
    return 0;
}
