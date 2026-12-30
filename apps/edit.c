/* ============================================================================
 * MAYNIX Standalone Windowed Text Editor (`apps/edit.c` -> `/bin/edit`)
 *   Uses `<libc/wm.h>` for a real draggable, resizable WM window!
 * ============================================================================ */

#include "../include/libc/wm.h"

#define ED_ROWS 28
#define ED_COLS 64

static char g_path[64];
static char g_lines[ED_ROWS * ED_COLS];
static char g_raw[2048];
static int  g_nlines;
static int  g_row;
static int  g_col;
static int  g_dirty;
static char g_msg[24];
static int  g_full_redraw;
static int  g_prev_row;
static int  g_dirty_row;
static int  g_dirty_toolbar;
static int  g_dirty_status;
static int  g_prev_dirty_flag;

static int s_len(const char *s) { int n = 0; while (s[n]) n++; return n; }
static void s_cpy(char *d, const char *s, int cap) {
    int i = 0; while (s[i] && i < cap - 1) { d[i] = s[i]; i++; } d[i] = 0;
}
static char *ed_line(int r) { return &g_lines[r * ED_COLS]; }

static void ed_load(const char *path) {
    s_cpy(g_path, path, 64);
    int r;
    for (r = 0; r < ED_ROWS; r++) ed_line(r)[0] = 0;
    g_nlines = 1; g_row = 0; g_col = 0; g_dirty = 0;
    g_full_redraw = 1; g_prev_row = 0; g_dirty_row = -1;
    g_dirty_toolbar = 1; g_dirty_status = 1; g_prev_dirty_flag = 0;
    s_cpy(g_msg, "Loaded", 24);

    int fd = open(path, 0);
    if (fd < 0) { s_cpy(g_msg, "New file", 24); return; }
    int n = read(fd, g_raw, 2047);
    close(fd);
    if (n <= 0) return;
    g_raw[n] = 0;

    int i = 0, col = 0;
    r = 0;
    while (i < n && r < ED_ROWS) {
        char c = g_raw[i++];
        if (c == '\n') { ed_line(r)[col] = 0; r++; col = 0; }
        else if (c >= 32 && c < 127 && col < ED_COLS - 1) ed_line(r)[col++] = c;
    }
    if (r < ED_ROWS) ed_line(r)[col] = 0;
    g_nlines = (col > 0 || r == 0) ? (r + 1) : r;
    if (g_nlines > ED_ROWS) g_nlines = ED_ROWS;
}

static void ed_save(void) {
    int fd = open(g_path, 13);
    if (fd < 0) { s_cpy(g_msg, "Save err", 24); return; }
    int r;
    for (r = 0; r < g_nlines; r++) {
        char *ln = ed_line(r);
        int len = s_len(ln);
        if (len > 0) write(fd, ln, len);
        char nl = '\n';
        write(fd, &nl, 1);
    }
    close(fd);
    g_dirty = 0;
    g_dirty_toolbar = 1;
    g_dirty_status = 1;
    s_cpy(g_msg, "Saved!", 24);
}

static void ed_draw_toolbar(int w, int tb, int wht) {
    wm_rect(0, 0, w, 22, tb);
    wm_rect(4, 3, 46, 16, rgb(42, 124, 68));
    wm_text(10, 7, "SAVE", wht, rgb(42, 124, 68));
    wm_text(58, 7, g_path, rgb(255, 224, 96), tb);
    if (g_dirty) wm_text(w - 28, 7, "[*]", rgb(255, 160, 96), tb);
}

static void ed_draw_line(int r, int w, int bg, int wht) {
    int ry = 26 + r * 11;
    int lbg = (r == g_row) ? rgb(26, 36, 56) : bg;
    wm_rect(0, ry - 1, w, 11, lbg);
    wm_int(4, ry, r + 1, rgb(100, 128, 168), lbg);
    wm_text(28, ry, ed_line(r), wht, lbg);
    if (r == g_row) wm_rect(28 + g_col * 8, ry, 2, 9, rgb(100, 250, 160));
}

static void ed_draw_status(int w, int h, int tb, int wht) {
    wm_rect(0, h - 16, w, 16, tb);
    wm_text(6, h - 12, g_msg, rgb(120, 245, 165), tb);
    wm_text(w - 108, h - 12, "Ln:", rgb(180, 200, 224), tb);
    wm_int(w - 82, h - 12, g_row + 1, wht, tb);
    wm_text(w - 54, h - 12, "Col:", rgb(180, 200, 224), tb);
    wm_int(w - 20, h - 12, g_col + 1, wht, tb);
}

static void ed_draw(int wid) {
    wm_begin_draw(wid);
    if (wm_skip_draw()) { wm_end_draw(wid); return; }
    int w = wm_width(), h = wm_height();
    int bg = rgb(16, 22, 34);
    int tb = rgb(26, 38, 60);
    int wht = rgb(240, 246, 255);
    int max_r = sdiv(h - 42, 11);
    if (max_r > ED_ROWS) max_r = ED_ROWS;

    if (wm_needs_full_redraw()) g_full_redraw = 1;
    if (g_dirty != g_prev_dirty_flag) g_dirty_toolbar = 1;

    if (g_full_redraw) {
        wm_clear(bg);
        ed_draw_toolbar(w, tb, wht);
        int r;
        for (r = 0; r < g_nlines && r < max_r; r++) ed_draw_line(r, w, bg, wht);
        ed_draw_status(w, h, tb, wht);
    } else {
        if (g_dirty_toolbar) ed_draw_toolbar(w, tb, wht);
        if (g_prev_row != g_row && g_prev_row >= 0 && g_prev_row < g_nlines && g_prev_row < max_r) {
            ed_draw_line(g_prev_row, w, bg, wht);
        }
        if (g_dirty_row >= 0 && g_dirty_row != g_row && g_dirty_row != g_prev_row &&
            g_dirty_row < g_nlines && g_dirty_row < max_r) {
            ed_draw_line(g_dirty_row, w, bg, wht);
        }
        if (g_row >= 0 && g_row < g_nlines && g_row < max_r) {
            ed_draw_line(g_row, w, bg, wht);
        }
        if (g_dirty_status) ed_draw_status(w, h, tb, wht);
    }

    g_full_redraw = 0;
    g_dirty_toolbar = 0;
    g_dirty_status = 0;
    g_dirty_row = -1;
    g_prev_row = g_row;
    g_prev_dirty_flag = g_dirty;
    wm_end_draw(wid);
}

static void ed_key(int k) {
    char *ln = ed_line(g_row);
    int len = s_len(ln);
    if (k == KEY_UP && g_row > 0) {
        g_row--;
        int nl = s_len(ed_line(g_row));
        if (g_col > nl) g_col = nl;
        g_dirty_status = 1;
    } else if (k == KEY_DOWN && g_row + 1 < g_nlines) {
        g_row++;
        int nl = s_len(ed_line(g_row));
        if (g_col > nl) g_col = nl;
        g_dirty_status = 1;
    } else if (k == KEY_LEFT && g_col > 0) {
        g_col--;
        g_dirty_row = g_row;
        g_dirty_status = 1;
    } else if (k == KEY_RIGHT && g_col < len) {
        g_col++;
        g_dirty_row = g_row;
        g_dirty_status = 1;
    } else if ((k == 8 || k == 127) && g_col > 0) {
        int i;
        for (i = g_col - 1; i < len; i++) ln[i] = ln[i + 1];
        g_col--; g_dirty = 1;
        g_dirty_row = g_row;
        g_dirty_status = 1;
    } else if ((k == 10 || k == 13) && g_nlines < ED_ROWS) {
        int r;
        for (r = g_nlines; r > g_row + 1; r--) s_cpy(ed_line(r), ed_line(r - 1), ED_COLS);
        s_cpy(ed_line(g_row + 1), &ln[g_col], ED_COLS);
        ln[g_col] = 0;
        g_nlines++; g_row++; g_col = 0; g_dirty = 1;
        g_full_redraw = 1;
    } else if (k >= 32 && k < 127 && len < ED_COLS - 1) {
        int i;
        for (i = len + 1; i > g_col; i--) ln[i] = ln[i - 1];
        ln[g_col++] = k; g_dirty = 1;
        g_dirty_row = g_row;
        g_dirty_status = 1;
    }
}

int main(void) {
    int demo = 0;
    const char *path = "/etc/wm.conf";
    if (sys_argc() > 1) {
        char *a1 = (char *)sys_argv(1);
        if (a1 && a1[0] == '-' && a1[1] == 'd') demo = 1;
        else if (a1) path = a1;
    }

    ed_load(path);
    int wid = wm_create("Text Editor", 460, 320);
    if (wid < 0) return 1;

    ed_draw(wid);
    if (demo) {
        puts("edit: windowed <libc/wm.h> demo frame OK\n");
        wm_destroy(wid);
        return 0;
    }

    while (1) {
        int ev = wm_wait_event(wid);
        int et = ev_type(ev);
        if (et == WM_EV_CLOSE) break;
        if (et == WM_EV_REDRAW) { g_full_redraw = 1; ed_draw(wid); continue; }
        if (et == WM_EV_KEY) {
            int k = ev_key(ev);
            if (k == KEY_ESC) break;
            ed_key(k);
            ed_draw(wid);
        } else if (et == WM_EV_MOUSE_DOWN) {
            int mx = ev_mx(ev), my = ev_my(ev);
            if (my < 22 && mx >= 4 && mx < 50) { ed_save(); ed_draw(wid); }
            else if (my >= 26 && my < wm_height() - 16) {
                int r = sdiv(my - 26, 11);
                int c = sdiv(mx - 28, 8);
                if (r >= 0 && r < g_nlines) {
                    g_row = r;
                    int len = s_len(ed_line(r));
                    g_col = (c < 0) ? 0 : (c > len ? len : c);
                    g_dirty_row = g_row;
                    g_dirty_status = 1;
                    ed_draw(wid);
                }
            }
        }
    }
    wm_destroy(wid);
    return 0;
}
