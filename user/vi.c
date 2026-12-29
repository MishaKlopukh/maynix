/* ============================================================================
 * MAYNIX CLI vi-like Modal Text Editor (/bin/vi, user/vi.c)
 *   Pure userspace editor using ONLY `include/libc/*` syscalls.
 *   VT100/ANSI full-screen rendering (24x80) with scrolling, status bar,
 *   line numbers, yank/paste, search, undo, and standard vi motions.
 * ============================================================================ */

#include "../include/libc/stdio.h"
#include "../include/libc/unistd.h"
#include "../include/libc/string.h"
#include "../include/libc/ctype.h"

#define VI_MAX_LINES  320
#define VI_LINE_CAP   128
#define VI_RAW_CAP    16384
#define VI_SCR_ROWS   23
#define VI_SCR_COLS   80

#define MODE_NORMAL   0
#define MODE_INSERT   1
#define MODE_COMMAND  2
#define MODE_SEARCH   3

static char *g_lines;       /* VI_MAX_LINES * VI_LINE_CAP (40960 B) */
static char *g_raw;         /* VI_RAW_CAP (16384 B) */
static char *g_undo_buf;    /* 4096 B: simple line-level undo snapshot */

static int   g_nlines;
static int   g_row;
static int   g_col;
static int   g_top_row;
static int   g_left_col;
static int   g_mode;
static int   g_dirty;
static int   g_show_nu;

static char  g_path[64];
static char  g_cmd[64];
static int   g_cmd_len;
static char  g_msg[64];
static char  g_search[64];
static int   g_search_dir;  /* 1 = forward (/), -1 = backward (?) */
static char  g_yank[VI_LINE_CAP];
static int   g_has_yank;

/* Undo snapshot state */
static int   g_undo_valid;
static int   g_undo_nlines;
static int   g_undo_row;
static int   g_undo_col;

static char *vi_line(int r) {
    return &g_lines[r * VI_LINE_CAP];
}

static void vi_save_undo(void) {
    int pos = 0, r, c;
    for (r = 0; r < g_nlines && pos < 4090; r++) {
        char *ln = vi_line(r);
        for (c = 0; ln[c] && pos < 4090; c++) {
            g_undo_buf[pos++] = ln[c];
        }
        g_undo_buf[pos++] = '\n';
    }
    g_undo_buf[pos] = 0;
    g_undo_nlines = g_nlines;
    g_undo_row = g_row;
    g_undo_col = g_col;
    g_undo_valid = 1;
}

static void vi_restore_undo(void) {
    if (!g_undo_valid) {
        k_strncpy(g_msg, "Already at oldest change", 64);
        return;
    }
    int i, r = 0, c = 0;
    for (i = 0; i < VI_MAX_LINES * VI_LINE_CAP; i++) g_lines[i] = 0;
    for (i = 0; g_undo_buf[i] && r < VI_MAX_LINES; i++) {
        if (g_undo_buf[i] == '\n') {
            vi_line(r)[c] = 0;
            r++;
            c = 0;
        } else if (c < VI_LINE_CAP - 1) {
            vi_line(r)[c++] = g_undo_buf[i];
        }
    }
    g_nlines = (r > 0) ? r : 1;
    if (g_nlines > VI_MAX_LINES) g_nlines = VI_MAX_LINES;
    g_row = g_undo_row;
    if (g_row >= g_nlines) g_row = g_nlines - 1;
    g_col = g_undo_col;
    g_dirty = 1;
    k_strncpy(g_msg, "Undid last change", 64);
}

static void vi_clamp_col(void) {
    int len = k_strlen(vi_line(g_row));
    int maxc = (g_mode == MODE_INSERT) ? len : (len > 0 ? len - 1 : 0);
    if (g_col > maxc) g_col = maxc;
    if (g_col < 0) g_col = 0;
}

static void vi_load(const char *path) {
    int i;
    for (i = 0; i < VI_MAX_LINES * VI_LINE_CAP; i++) g_lines[i] = 0;
    g_nlines = 1;
    g_row = 0;
    g_col = 0;
    g_top_row = 0;
    g_left_col = 0;
    g_dirty = 0;
    g_undo_valid = 0;
    if (!path || !path[0]) {
        g_path[0] = 0;
        return;
    }
    k_strncpy(g_path, path, 64);
    int n = u_read_file(path, g_raw, VI_RAW_CAP - 1);
    if (n <= 0) {
        k_strncpy(g_msg, "[New File]", 64);
        return;
    }
    int r = 0, c = 0;
    for (i = 0; i < n && r < VI_MAX_LINES; i++) {
        if (g_raw[i] == '\n') {
            vi_line(r)[c] = 0;
            r++;
            c = 0;
        } else if (g_raw[i] != '\r' && c < VI_LINE_CAP - 1) {
            vi_line(r)[c++] = g_raw[i];
        }
    }
    if (r < VI_MAX_LINES) vi_line(r)[c] = 0;
    g_nlines = (c > 0 || r == 0) ? (r + 1) : r;
    if (g_nlines < 1) g_nlines = 1;
    if (g_nlines > VI_MAX_LINES) g_nlines = VI_MAX_LINES;
    k_strncpy(g_msg, "loaded", 64);
}

static int vi_save(const char *path) {
    if (!path || !path[0]) {
        k_strncpy(g_msg, "E: no filename", 64);
        return -1;
    }
    int pos = 0, r, c;
    for (r = 0; r < g_nlines && pos < VI_RAW_CAP - 2; r++) {
        char *ln = vi_line(r);
        for (c = 0; ln[c] && pos < VI_RAW_CAP - 2; c++) {
            g_raw[pos++] = ln[c];
        }
        g_raw[pos++] = '\n';
    }
    g_raw[pos] = 0;
    if (u_write_file(path, g_raw, pos) < 0) {
        k_strncpy(g_msg, "E: write failed", 64);
        return -1;
    }
    k_strncpy(g_path, path, 64);
    g_dirty = 0;
    k_strncpy(g_msg, "written", 64);
    return 0;
}

static void vi_insert_char(int ch) {
    char *ln = vi_line(g_row);
    int len = k_strlen(ln);
    if (len >= VI_LINE_CAP - 1) return;
    int i;
    for (i = len; i >= g_col; i--) ln[i + 1] = ln[i];
    ln[g_col++] = ch;
    g_dirty = 1;
}

static void vi_delete_char(int col) {
    char *ln = vi_line(g_row);
    int len = k_strlen(ln);
    if (col < 0 || col >= len) return;
    int i;
    for (i = col; i < len; i++) ln[i] = ln[i + 1];
    g_dirty = 1;
}

static void vi_split_line(void) {
    if (g_nlines >= VI_MAX_LINES) return;
    int r;
    for (r = g_nlines; r > g_row + 1; r--) {
        k_strncpy(vi_line(r), vi_line(r - 1), VI_LINE_CAP);
    }
    char *cur = vi_line(g_row);
    k_strncpy(vi_line(g_row + 1), &cur[g_col], VI_LINE_CAP);
    cur[g_col] = 0;
    g_nlines++;
    g_row++;
    g_col = 0;
    g_dirty = 1;
}

static void vi_join_line(int r) {
    if (r < 0 || r + 1 >= g_nlines) return;
    char *a = vi_line(r);
    char *b = vi_line(r + 1);
    int alen = k_strlen(a);
    int blen = k_strlen(b);
    if (alen + blen >= VI_LINE_CAP - 1) {
        blen = VI_LINE_CAP - 1 - alen;
    }
    int i;
    for (i = 0; i < blen; i++) a[alen + i] = b[i];
    a[alen + blen] = 0;
    for (i = r + 1; i < g_nlines - 1; i++) {
        k_strncpy(vi_line(i), vi_line(i + 1), VI_LINE_CAP);
    }
    g_nlines--;
    g_dirty = 1;
}

static void vi_delete_line(void) {
    k_strncpy(g_yank, vi_line(g_row), VI_LINE_CAP);
    g_has_yank = 1;
    if (g_nlines <= 1) {
        vi_line(0)[0] = 0;
        g_row = 0;
        g_col = 0;
        g_dirty = 1;
        return;
    }
    int r;
    for (r = g_row; r < g_nlines - 1; r++) {
        k_strncpy(vi_line(r), vi_line(r + 1), VI_LINE_CAP);
    }
    g_nlines--;
    if (g_row >= g_nlines) g_row = g_nlines - 1;
    vi_clamp_col();
    g_dirty = 1;
}

static int vi_is_word_char(int ch) {
    return u_isalnum(ch) || ch == '_';
}

static void vi_move_word_next(void) {
    char *ln = vi_line(g_row);
    int len = k_strlen(ln);
    if (g_col < len) {
        if (vi_is_word_char(ln[g_col])) {
            while (g_col < len && vi_is_word_char(ln[g_col])) g_col++;
        } else if (ln[g_col] != ' ' && ln[g_col] != '\t') {
            while (g_col < len && !vi_is_word_char(ln[g_col]) &&
                   ln[g_col] != ' ' && ln[g_col] != '\t') g_col++;
        }
        while (g_col < len && (ln[g_col] == ' ' || ln[g_col] == '\t')) g_col++;
    }
    if (g_col >= len && g_row + 1 < g_nlines) {
        g_row++;
        g_col = 0;
        ln = vi_line(g_row);
        while (ln[g_col] == ' ' || ln[g_col] == '\t') g_col++;
    }
    vi_clamp_col();
}

static void vi_move_word_prev(void) {
    if (g_col == 0) {
        if (g_row > 0) {
            g_row--;
            g_col = k_strlen(vi_line(g_row));
        }
        vi_clamp_col();
        return;
    }
    char *ln = vi_line(g_row);
    g_col--;
    while (g_col > 0 && (ln[g_col] == ' ' || ln[g_col] == '\t')) g_col--;
    if (vi_is_word_char(ln[g_col])) {
        while (g_col > 0 && vi_is_word_char(ln[g_col - 1])) g_col--;
    } else {
        while (g_col > 0 && !vi_is_word_char(ln[g_col - 1]) &&
               ln[g_col - 1] != ' ' && ln[g_col - 1] != '\t') g_col--;
    }
    vi_clamp_col();
}

static void vi_move_word_end(void) {
    char *ln = vi_line(g_row);
    int len = k_strlen(ln);
    if (g_col + 1 >= len) {
        if (g_row + 1 < g_nlines) {
            g_row++;
            g_col = 0;
            ln = vi_line(g_row);
            len = k_strlen(ln);
        } else {
            return;
        }
    } else {
        g_col++;
    }
    while (g_col < len && (ln[g_col] == ' ' || ln[g_col] == '\t')) g_col++;
    if (g_col < len) {
        if (vi_is_word_char(ln[g_col])) {
            while (g_col + 1 < len && vi_is_word_char(ln[g_col + 1])) g_col++;
        } else {
            while (g_col + 1 < len && !vi_is_word_char(ln[g_col + 1]) &&
                   ln[g_col + 1] != ' ' && ln[g_col + 1] != '\t') g_col++;
        }
    }
    vi_clamp_col();
}

static void vi_do_search(int dir) {
    if (!g_search[0]) {
        k_strncpy(g_msg, "E: no search pattern", 64);
        return;
    }
    int r = g_row;
    int c = g_col + dir;
    int steps;
    for (steps = 0; steps < g_nlines; steps++) {
        char *ln = vi_line(r);
        int len = k_strlen(ln);
        int patlen = k_strlen(g_search);
        if (dir > 0) {
            int i;
            for (i = (c < 0 ? 0 : c); i <= len - patlen; i++) {
                if (k_strncmp(&ln[i], g_search, patlen) == 0) {
                    g_row = r;
                    g_col = i;
                    vi_clamp_col();
                    return;
                }
            }
            r = (r + 1) % g_nlines;
            c = 0;
        } else {
            int i;
            int start = (c >= len) ? len - patlen : c;
            for (i = start; i >= 0; i--) {
                if (k_strncmp(&ln[i], g_search, patlen) == 0) {
                    g_row = r;
                    g_col = i;
                    vi_clamp_col();
                    return;
                }
            }
            r = (r - 1 + g_nlines) % g_nlines;
            c = k_strlen(vi_line(r));
        }
    }
    k_strncpy(g_msg, "Pattern not found", 64);
}

static void vi_render(void) {
    int nu_w = g_show_nu ? 4 : 0;
    int text_cols = VI_SCR_COLS - nu_w;

    if (g_row < g_top_row) g_top_row = g_row;
    if (g_row >= g_top_row + VI_SCR_ROWS) g_top_row = g_row - VI_SCR_ROWS + 1;
    if (g_col < g_left_col) g_left_col = g_col;
    if (g_col >= g_left_col + text_cols) g_left_col = g_col - text_cols + 1;

    u_printf("\x1b[?25l\x1b[H");
    int sr;
    for (sr = 0; sr < VI_SCR_ROWS; sr++) {
        int r = g_top_row + sr;
        if (r < g_nlines) {
            if (g_show_nu) u_printf("%3d ", r + 1);
            char *ln = vi_line(r);
            int len = k_strlen(ln);
            int c;
            for (c = 0; c < text_cols; c++) {
                int idx = g_left_col + c;
                if (idx < len) u_printf("%c", ln[idx]);
                else break;
            }
        } else {
            u_printf("~");
        }
        u_printf("\x1b[K\n");
    }

    /* Status / command line on row 24 */
    u_printf("\x1b[7m");
    if (g_mode == MODE_COMMAND) {
        u_printf(":%s\x1b[K\x1b[0m", g_cmd);
        u_printf("\x1b[?25h\x1b[24;%dH", g_cmd_len + 2);
        return;
    }
    if (g_mode == MODE_SEARCH) {
        u_printf("%c%s\x1b[K\x1b[0m", (g_search_dir > 0) ? '/' : '?', g_cmd);
        u_printf("\x1b[?25h\x1b[24;%dH", g_cmd_len + 2);
        return;
    }

    const char *mstr = (g_mode == MODE_INSERT) ? "-- INSERT --" : "NORMAL";
    const char *fname = g_path[0] ? g_path : "[No Name]";
    u_printf(" %s%s | %s | %d:%d %s\x1b[K\x1b[0m",
             fname, g_dirty ? " [+]" : "", mstr,
             g_row + 1, g_col + 1, g_msg);

    int cur_r = (g_row - g_top_row) + 1;
    int cur_c = nu_w + (g_col - g_left_col) + 1;
    u_printf("\x1b[?25h\x1b[%d;%dH", cur_r, cur_c);
}

static int vi_parse_int(const char *s) {
    int v = 0;
    while (*s >= '0' && *s <= '9') {
        v = v * 10 + (*s - '0');
        s++;
    }
    return v;
}

int main(void) {
    int vi_bank = u_bank_alloc();
    if (vi_bank < 0) return 1;
    int vi_base = u_bank_map(1, vi_bank);
    g_lines    = (char *)vi_base;
    g_raw      = (char *)(vi_base + VI_MAX_LINES * VI_LINE_CAP);
    g_undo_buf = (char *)(vi_base + VI_MAX_LINES * VI_LINE_CAP + VI_RAW_CAP);

    int argc = u_argc();
    vi_load((argc > 1) ? u_argv(1) : "/tmp/untitled.txt");
    g_mode = MODE_NORMAL;
    g_show_nu = 0;
    g_has_yank = 0;
    g_search[0] = 0;
    g_search_dir = 1;

    int prev_d = 0;
    int prev_g = 0;
    int prev_y = 0;
    int prev_c = 0;
    int prev_r = 0;
    int count = 0;

    while (1) {
        vi_render();
        int c = u_getc();
        if (c < 0) break;
        g_msg[0] = 0;

        if (g_mode == MODE_NORMAL) {
            if (prev_r) {
                if (u_isprint(c)) {
                    char *ln = vi_line(g_row);
                    if (g_col < k_strlen(ln)) {
                        vi_save_undo();
                        ln[g_col] = c;
                        g_dirty = 1;
                    }
                }
                prev_r = 0;
                count = 0;
                continue;
            }
            if (c >= '1' && c <= '9' && !prev_d && !prev_g && !prev_y && !prev_c) {
                count = count * 10 + (c - '0');
                continue;
            }
            if (c == '0' && count > 0) {
                count = count * 10;
                continue;
            }
            int n = (count > 0) ? count : 1;

            if (c == 'h') {
                g_col -= n;
                if (g_col < 0) g_col = 0;
                prev_d = prev_g = prev_y = prev_c = count = 0;
            } else if (c == 'l') {
                g_col += n;
                vi_clamp_col();
                prev_d = prev_g = prev_y = prev_c = count = 0;
            } else if (c == 'j') {
                g_row += n;
                if (g_row >= g_nlines) g_row = g_nlines - 1;
                vi_clamp_col();
                prev_d = prev_g = prev_y = prev_c = count = 0;
            } else if (c == 'k') {
                g_row -= n;
                if (g_row < 0) g_row = 0;
                vi_clamp_col();
                prev_d = prev_g = prev_y = prev_c = count = 0;
            } else if (c == '0') {
                g_col = 0;
                prev_d = prev_g = prev_y = prev_c = count = 0;
            } else if (c == '^') {
                char *ln = vi_line(g_row);
                g_col = 0;
                while (ln[g_col] == ' ' || ln[g_col] == '\t') g_col++;
                vi_clamp_col();
                prev_d = prev_g = prev_y = prev_c = count = 0;
            } else if (c == '$') {
                g_col = k_strlen(vi_line(g_row));
                vi_clamp_col();
                prev_d = prev_g = prev_y = prev_c = count = 0;
            } else if (c == 'w') {
                if (prev_d) {
                    vi_save_undo();
                    int old_col = g_col;
                    vi_move_word_next();
                    while (old_col < g_col) {
                        vi_delete_char(old_col);
                        g_col--;
                    }
                    vi_clamp_col();
                    prev_d = 0;
                } else {
                    int i;
                    for (i = 0; i < n; i++) vi_move_word_next();
                }
                prev_g = prev_y = prev_c = count = 0;
            } else if (c == 'b') {
                int i;
                for (i = 0; i < n; i++) vi_move_word_prev();
                prev_d = prev_g = prev_y = prev_c = count = 0;
            } else if (c == 'e') {
                int i;
                for (i = 0; i < n; i++) vi_move_word_end();
                prev_d = prev_g = prev_y = prev_c = count = 0;
            } else if (c == 'g') {
                if (prev_g) {
                    g_row = 0;
                    vi_clamp_col();
                    prev_g = 0;
                } else {
                    prev_g = 1;
                }
                prev_d = prev_y = prev_c = count = 0;
            } else if (c == 'G') {
                g_row = (count > 0) ? (count - 1) : (g_nlines - 1);
                if (g_row >= g_nlines) g_row = g_nlines - 1;
                if (g_row < 0) g_row = 0;
                vi_clamp_col();
                prev_d = prev_g = prev_y = prev_c = count = 0;
            } else if (c == 6) { /* Ctrl-F */
                g_row += VI_SCR_ROWS - 2;
                if (g_row >= g_nlines) g_row = g_nlines - 1;
                vi_clamp_col();
                prev_d = prev_g = prev_y = prev_c = count = 0;
            } else if (c == 2) { /* Ctrl-B */
                g_row -= VI_SCR_ROWS - 2;
                if (g_row < 0) g_row = 0;
                vi_clamp_col();
                prev_d = prev_g = prev_y = prev_c = count = 0;
            } else if (c == 4) { /* Ctrl-D */
                g_row += VI_SCR_ROWS / 2;
                if (g_row >= g_nlines) g_row = g_nlines - 1;
                vi_clamp_col();
                prev_d = prev_g = prev_y = prev_c = count = 0;
            } else if (c == 21) { /* Ctrl-U */
                g_row -= VI_SCR_ROWS / 2;
                if (g_row < 0) g_row = 0;
                vi_clamp_col();
                prev_d = prev_g = prev_y = prev_c = count = 0;
            } else if (c == 'i') {
                vi_save_undo();
                g_mode = MODE_INSERT;
                prev_d = prev_g = prev_y = prev_c = count = 0;
            } else if (c == 'I') {
                vi_save_undo();
                char *ln = vi_line(g_row);
                g_col = 0;
                while (ln[g_col] == ' ' || ln[g_col] == '\t') g_col++;
                g_mode = MODE_INSERT;
                prev_d = prev_g = prev_y = prev_c = count = 0;
            } else if (c == 'a') {
                vi_save_undo();
                if (vi_line(g_row)[g_col]) g_col++;
                g_mode = MODE_INSERT;
                prev_d = prev_g = prev_y = prev_c = count = 0;
            } else if (c == 'A') {
                vi_save_undo();
                g_col = k_strlen(vi_line(g_row));
                g_mode = MODE_INSERT;
                prev_d = prev_g = prev_y = prev_c = count = 0;
            } else if (c == 'o') {
                vi_save_undo();
                g_col = k_strlen(vi_line(g_row));
                vi_split_line();
                g_mode = MODE_INSERT;
                prev_d = prev_g = prev_y = prev_c = count = 0;
            } else if (c == 'O') {
                vi_save_undo();
                g_col = 0;
                vi_split_line();
                if (g_row > 0) g_row--;
                g_col = 0;
                g_mode = MODE_INSERT;
                prev_d = prev_g = prev_y = prev_c = count = 0;
            } else if (c == 'x') {
                vi_save_undo();
                int i;
                for (i = 0; i < n; i++) vi_delete_char(g_col);
                vi_clamp_col();
                prev_d = prev_g = prev_y = prev_c = count = 0;
            } else if (c == 'X') {
                vi_save_undo();
                int i;
                for (i = 0; i < n && g_col > 0; i++) {
                    g_col--;
                    vi_delete_char(g_col);
                }
                vi_clamp_col();
                prev_d = prev_g = prev_y = prev_c = count = 0;
            } else if (c == 'r') {
                prev_r = 1;
                prev_d = prev_g = prev_y = prev_c = 0;
            } else if (c == 'J') {
                if (g_row + 1 < g_nlines) {
                    vi_save_undo();
                    g_col = k_strlen(vi_line(g_row));
                    vi_join_line(g_row);
                    vi_clamp_col();
                }
                prev_d = prev_g = prev_y = prev_c = count = 0;
            } else if (c == 'D') {
                vi_save_undo();
                vi_line(g_row)[g_col] = 0;
                vi_clamp_col();
                g_dirty = 1;
                prev_d = prev_g = prev_y = prev_c = count = 0;
            } else if (c == 'C') {
                vi_save_undo();
                vi_line(g_row)[g_col] = 0;
                g_mode = MODE_INSERT;
                g_dirty = 1;
                prev_d = prev_g = prev_y = prev_c = count = 0;
            } else if (c == 'd') {
                if (prev_d) {
                    vi_save_undo();
                    int i;
                    for (i = 0; i < n; i++) vi_delete_line();
                    prev_d = 0;
                    count = 0;
                } else {
                    prev_d = 1;
                }
                prev_g = prev_y = prev_c = 0;
            } else if (c == 'y') {
                if (prev_y) {
                    k_strncpy(g_yank, vi_line(g_row), VI_LINE_CAP);
                    g_has_yank = 1;
                    k_strncpy(g_msg, "1 line yanked", 64);
                    prev_y = 0;
                    count = 0;
                } else {
                    prev_y = 1;
                }
                prev_d = prev_g = prev_c = 0;
            } else if (c == 'c') {
                if (prev_c) {
                    vi_save_undo();
                    vi_line(g_row)[0] = 0;
                    g_col = 0;
                    g_mode = MODE_INSERT;
                    g_dirty = 1;
                    prev_c = 0;
                    count = 0;
                } else {
                    prev_c = 1;
                }
                prev_d = prev_g = prev_y = 0;
            } else if (c == 'p' || c == 'P') {
                if (g_has_yank && g_nlines < VI_MAX_LINES) {
                    vi_save_undo();
                    int ins = (c == 'p') ? (g_row + 1) : g_row;
                    int r;
                    for (r = g_nlines; r > ins; r--) {
                        k_strncpy(vi_line(r), vi_line(r - 1), VI_LINE_CAP);
                    }
                    k_strncpy(vi_line(ins), g_yank, VI_LINE_CAP);
                    g_nlines++;
                    g_row = ins;
                    g_col = 0;
                    g_dirty = 1;
                }
                prev_d = prev_g = prev_y = prev_c = count = 0;
            } else if (c == 'u') {
                vi_restore_undo();
                prev_d = prev_g = prev_y = prev_c = count = 0;
            } else if (c == '/' || c == '?') {
                g_mode = MODE_SEARCH;
                g_search_dir = (c == '/') ? 1 : -1;
                g_cmd_len = 0;
                g_cmd[0] = 0;
                prev_d = prev_g = prev_y = prev_c = count = 0;
            } else if (c == 'n') {
                vi_do_search(g_search_dir);
                prev_d = prev_g = prev_y = prev_c = count = 0;
            } else if (c == 'N') {
                vi_do_search(-g_search_dir);
                prev_d = prev_g = prev_y = prev_c = count = 0;
            } else if (c == ':') {
                g_mode = MODE_COMMAND;
                g_cmd_len = 0;
                g_cmd[0] = 0;
                prev_d = prev_g = prev_y = prev_c = count = 0;
            } else {
                prev_d = prev_g = prev_y = prev_c = count = 0;
            }
        } else if (g_mode == MODE_INSERT) {
            if (c == 27 || c == 3) { /* ESC or Ctrl-C */
                g_mode = MODE_NORMAL;
                if (g_col > 0) g_col--;
                vi_clamp_col();
            } else if (c == '\n' || c == '\r') {
                vi_split_line();
            } else if (c == 8 || c == 127) {
                if (g_col > 0) {
                    g_col--;
                    vi_delete_char(g_col);
                } else if (g_row > 0) {
                    int prev_len = k_strlen(vi_line(g_row - 1));
                    vi_join_line(g_row - 1);
                    g_row--;
                    g_col = prev_len;
                }
            } else if (c == '\t') {
                int spaces = 4 - (g_col % 4);
                int i;
                for (i = 0; i < spaces; i++) vi_insert_char(' ');
            } else if (u_isprint(c)) {
                vi_insert_char(c);
            }
        } else if (g_mode == MODE_SEARCH) {
            if (c == 27 || c == 3) {
                g_mode = MODE_NORMAL;
            } else if (c == '\n' || c == '\r') {
                g_cmd[g_cmd_len] = 0;
                g_mode = MODE_NORMAL;
                if (g_cmd_len > 0) k_strncpy(g_search, g_cmd, 64);
                vi_do_search(g_search_dir);
            } else if (c == 8 || c == 127) {
                if (g_cmd_len > 0) g_cmd[--g_cmd_len] = 0;
            } else if (u_isprint(c) && g_cmd_len < 63) {
                g_cmd[g_cmd_len++] = c;
                g_cmd[g_cmd_len] = 0;
            }
        } else { /* MODE_COMMAND */
            if (c == 27 || c == 3) {
                g_mode = MODE_NORMAL;
            } else if (c == '\n' || c == '\r') {
                g_cmd[g_cmd_len] = 0;
                g_mode = MODE_NORMAL;
                if (k_strcmp(g_cmd, "q!") == 0) {
                    break;
                } else if (k_strcmp(g_cmd, "q") == 0) {
                    if (g_dirty) {
                        k_strncpy(g_msg, "E: unsaved changes (use :q!)", 64);
                    } else {
                        break;
                    }
                } else if (k_strcmp(g_cmd, "w") == 0) {
                    vi_save(g_path);
                } else if (k_strncmp(g_cmd, "w ", 2) == 0) {
                    vi_save(&g_cmd[2]);
                } else if (k_strcmp(g_cmd, "wq") == 0 || k_strcmp(g_cmd, "x") == 0) {
                    if (vi_save(g_path) == 0) break;
                } else if (k_strncmp(g_cmd, "e ", 2) == 0) {
                    vi_load(&g_cmd[2]);
                } else if (k_strcmp(g_cmd, "set nu") == 0) {
                    g_show_nu = 1;
                } else if (k_strcmp(g_cmd, "set nonu") == 0) {
                    g_show_nu = 0;
                } else if (g_cmd[0] >= '0' && g_cmd[0] <= '9') {
                    int ln = vi_parse_int(g_cmd);
                    if (ln >= 1) {
                        g_row = ln - 1;
                        if (g_row >= g_nlines) g_row = g_nlines - 1;
                        vi_clamp_col();
                    }
                } else if (g_cmd[0]) {
                    k_strncpy(g_msg, "E: unknown command", 64);
                }
            } else if (c == 8 || c == 127) {
                if (g_cmd_len > 0) g_cmd[--g_cmd_len] = 0;
            } else if (u_isprint(c) && g_cmd_len < 63) {
                g_cmd[g_cmd_len++] = c;
                g_cmd[g_cmd_len] = 0;
            }
        }
    }

    u_printf("\x1b[2J\x1b[H\x1b[?25h");
    u_printf("vi: %s (%d lines) %s\n", g_path, g_nlines, g_msg);
    u_bank_free(vi_bank);
    return 0;
}
