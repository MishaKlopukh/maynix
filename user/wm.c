/* ============================================================================
 * MAYNIX Configurable Multi-Instance Graphical Window Manager (`user/wm.c`)
 *
 *   Features:
 *     - Configurable resolution & theme via `/etc/wm.conf` (default 640x480)
 *     - True multi-instance dynamic window pool (up to 12 concurrent windows):
 *         * Up to 4 independent Terminal Emulators (+TRM)
 *         * Up to 4 independent Graphical Text Editors (+EDT) with Save/Edit
 *         * Up to 2 independent File Browsers (+FLS) (opens files in Editor!)
 *         * Up to 2 independent HW-Divider Calculators (+CLC)
 *         * System Monitor (+SYS) showing SMP, tiles, and 16x4Kw bank map
 *     - Z-ordered compositing, titlebar dragging, [X] close, taskbar window tabs
 * ============================================================================ */

#include "wm.h"
#include "coreutils.h"
#include "sh.h"
#include "../include/maynix/hw.h"
#include "../include/libc/stdio.h"
#include "../include/libc/unistd.h"
#include "../include/libc/stdlib.h"
#include "../include/libc/string.h"
#include "../include/libc/ctype.h"
#include "../kernel/io.h"
#include "../kernel/vmm.h"
#include "../kernel/res.h"
#include "../kernel/fs.h"
#include "../drivers/fb.h"
#include "../drivers/math_hw.h"

#define WM_MAX_WINS   10
#define WM_MAX_TERMS  2
#define WM_MAX_EDITS  2
#define WM_MAX_FILES  2
#define WM_MAX_CALCS  2

#define W_NONE  0
#define W_TERM  1
#define W_EDIT  2
#define W_FILES 3
#define W_CALC  4
#define W_SYS   5

#define TERM_COLS  44
#define TERM_ROWS  20
#define TERM_CELLS 880 /* 44 * 20 */

#define EDIT_COLS  40
#define EDIT_ROWS  18
#define EDIT_CELLS 720 /* 40 * 18 */

/* Configurable WM parameters (loaded from /etc/wm.conf) */
static int g_wm_w;
static int g_wm_h;
static int g_wm_bar_h;
static int g_wm_col_bg;
static int g_wm_col_bar;
static int g_wm_col_acc;

/* Window pool */
static int  g_win_used[WM_MAX_WINS];
static int  g_win_kind[WM_MAX_WINS];
static int  g_win_app[WM_MAX_WINS];
static int  g_win_x[WM_MAX_WINS];
static int  g_win_y[WM_MAX_WINS];
static int  g_win_w[WM_MAX_WINS];
static int  g_win_h[WM_MAX_WINS];
static char g_win_title[WM_MAX_WINS * 20];
static int  g_zorder[WM_MAX_WINS];
static int  g_zcount;
static int  g_focus_win;
static int  g_drag_win;
static int  g_drag_ox;
static int  g_drag_oy;
static int  g_resize_win;
static int  g_resize_mx;
static int  g_resize_my;
static int  g_resize_ow;
static int  g_resize_oh;
static int  g_games_menu;

/* Multi-instance Terminal state (4 instances) */
static int  g_term_used[WM_MAX_TERMS];
static char g_term_buf[WM_MAX_TERMS * TERM_CELLS];
static int  g_term_cx[WM_MAX_TERMS];
static int  g_term_cy[WM_MAX_TERMS];
static char g_term_in[WM_MAX_TERMS * 48];
static int  g_term_in_len[WM_MAX_TERMS];
static int  g_active_term_slot;

/* Multi-instance Graphical Text Editor state (4 instances) */
static int  g_ed_used[WM_MAX_EDITS];
static char g_ed_path[WM_MAX_EDITS * 32];
static char g_ed_buf[WM_MAX_EDITS * EDIT_CELLS];
static int  g_ed_nlines[WM_MAX_EDITS];
static int  g_ed_row[WM_MAX_EDITS];
static int  g_ed_col[WM_MAX_EDITS];
static int  g_ed_dirty[WM_MAX_EDITS];
static char g_ed_status[WM_MAX_EDITS * 24];

/* Multi-instance File Browser state (2 instances) */
static int  g_fl_used[WM_MAX_FILES];
static char g_fl_dir[WM_MAX_FILES * 32];
static int  g_fl_sel[WM_MAX_FILES];

/* Multi-instance Calculator state (2 instances) */
static int  g_cl_used[WM_MAX_CALCS];
static int  g_cl_acc[WM_MAX_CALCS];
static int  g_cl_cur[WM_MAX_CALCS];
static int  g_cl_op[WM_MAX_CALCS];
static int  g_cl_fresh[WM_MAX_CALCS];

static char g_wm_io_tmp[512];

/* -------------------------------------------------------------------------- */
/* /etc/wm.conf parser                                                        */
/* -------------------------------------------------------------------------- */
static int wm_parse_num(const char *s) {
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        int v = 0, i = 2;
        while (s[i]) {
            int c = s[i], d = -1;
            if (c >= '0' && c <= '9') d = c - '0';
            else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
            if (d < 0) break;
            v = (v << 4) | d;
            i++;
        }
        return v;
    }
    return u_atoi(s);
}

static void wm_load_config(void) {
    g_wm_w       = 640;
    g_wm_h       = 480;
    g_wm_bar_h   = 22;
    g_wm_col_bg  = drv_rgb(16, 24, 40);
    g_wm_col_bar = drv_rgb(27, 42, 68);
    g_wm_col_acc = drv_rgb(56, 116, 203);

    int n = u_read_file("/etc/wm.conf", g_wm_io_tmp, 512);
    if (n <= 0) return;
    int i = 0;
    while (i < n) {
        char ln[64]; int k = 0;
        while (i < n && g_wm_io_tmp[i] != '\n' && k < 63) ln[k++] = g_wm_io_tmp[i++];
        if (i < n && g_wm_io_tmp[i] == '\n') i++;
        ln[k] = 0;
        if (k_strncmp(ln, "width=", 6) == 0)   g_wm_w = wm_parse_num(&ln[6]);
        else if (k_strncmp(ln, "height=", 7) == 0)  g_wm_h = wm_parse_num(&ln[7]);
        else if (k_strncmp(ln, "taskbar=", 8) == 0) g_wm_bar_h = wm_parse_num(&ln[8]);
        else if (k_strncmp(ln, "bg=", 3) == 0)      g_wm_col_bg = wm_parse_num(&ln[3]);
        else if (k_strncmp(ln, "bar=", 4) == 0)     g_wm_col_bar = wm_parse_num(&ln[4]);
        else if (k_strncmp(ln, "accent=", 7) == 0)  g_wm_col_acc = wm_parse_num(&ln[7]);
    }
    if (g_wm_w < 256) g_wm_w = 256;
    if (g_wm_h < 192) g_wm_h = 192;
    if (g_wm_bar_h < 16 || g_wm_bar_h > 32) g_wm_bar_h = 22;
}

/* -------------------------------------------------------------------------- */
/* Terminal Instance Helpers                                                  */
/* -------------------------------------------------------------------------- */
static void term_scroll(int t) {
    int base = t * TERM_CELLS;
    int r, c;
    for (r = 0; r < TERM_ROWS - 1; r++) {
        for (c = 0; c < TERM_COLS; c++) {
            g_term_buf[base + r * TERM_COLS + c] = g_term_buf[base + (r + 1) * TERM_COLS + c];
        }
    }
    for (c = 0; c < TERM_COLS; c++) g_term_buf[base + (TERM_ROWS - 1) * TERM_COLS + c] = ' ';
    g_term_cy[t] = TERM_ROWS - 1;
}

static void term_putc_slot(int t, int ch) {
    if (t < 0 || t >= WM_MAX_TERMS) return;
    int base = t * TERM_CELLS;
    if (ch == '\r') return;
    if (ch == '\n') {
        g_term_cx[t] = 0;
        g_term_cy[t]++;
        if (g_term_cy[t] >= TERM_ROWS) term_scroll(t);
        return;
    }
    if (ch == '\t') ch = ' ';
    if (ch >= 32 && ch < 127) {
        g_term_buf[base + g_term_cy[t] * TERM_COLS + g_term_cx[t]] = ch;
        g_term_cx[t]++;
        if (g_term_cx[t] >= TERM_COLS) {
            g_term_cx[t] = 0;
            g_term_cy[t]++;
            if (g_term_cy[t] >= TERM_ROWS) term_scroll(t);
        }
    }
}

void wm_term_putc(int ch) {
    term_putc_slot(g_active_term_slot, ch);
}

static void term_puts_slot(int t, const char *s) {
    int i = 0;
    while (s[i]) term_putc_slot(t, s[i++]);
}

static void term_exec_slot(int t, const char *cmd) {
    g_active_term_slot = t;
    term_puts_slot(t, "$ ");
    term_puts_slot(t, cmd);
    term_putc_slot(t, '\n');
    sh_exec_line_in_term(cmd);
}

/* -------------------------------------------------------------------------- */
/* Graphical Text Editor Instance Helpers                                     */
/* -------------------------------------------------------------------------- */
static char *ed_line(int e, int r) {
    return &g_ed_buf[e * EDIT_CELLS + r * EDIT_COLS];
}

static void ed_load(int e, const char *path) {
    int base = e * EDIT_CELLS;
    int i;
    for (i = 0; i < EDIT_CELLS; i++) g_ed_buf[base + i] = 0;
    k_strncpy(&g_ed_path[e * 32], path ? path : "/tmp/new.txt", 32);
    g_ed_nlines[e] = 1;
    g_ed_row[e] = 0;
    g_ed_col[e] = 0;
    g_ed_dirty[e] = 0;
    k_strncpy(&g_ed_status[e * 24], "Loaded", 24);
    int n = u_read_file(&g_ed_path[e * 32], g_wm_io_tmp, 512);
    if (n <= 0) { k_strncpy(&g_ed_status[e * 24], "New file", 24); return; }
    int r = 0, c = 0;
    for (i = 0; i < n && r < EDIT_ROWS; i++) {
        if (g_wm_io_tmp[i] == '\n') {
            ed_line(e, r)[c] = 0;
            r++; c = 0;
        } else if (c < EDIT_COLS - 1) {
            ed_line(e, r)[c++] = g_wm_io_tmp[i];
        }
    }
    if (r < EDIT_ROWS) ed_line(e, r)[c] = 0;
    g_ed_nlines[e] = (c > 0 || r == 0) ? (r + 1) : r;
    if (g_ed_nlines[e] > EDIT_ROWS) g_ed_nlines[e] = EDIT_ROWS;
}

static void ed_save(int e) {
    int pos = 0, r, c;
    for (r = 0; r < g_ed_nlines[e] && pos < 510; r++) {
        char *ln = ed_line(e, r);
        for (c = 0; ln[c] && pos < 510; c++) g_wm_io_tmp[pos++] = ln[c];
        if (pos < 511) g_wm_io_tmp[pos++] = '\n';
    }
    g_wm_io_tmp[pos] = 0;
    if (u_write_file(&g_ed_path[e * 32], g_wm_io_tmp, pos) >= 0) {
        g_ed_dirty[e] = 0;
        k_strncpy(&g_ed_status[e * 24], "Saved!", 24);
    } else {
        k_strncpy(&g_ed_status[e * 24], "Save ERR", 24);
    }
}

static void ed_handle_key(int e, int key) {
    if (key == 19) { ed_save(e); return; } /* Ctrl+S */
    if (key == 0x100) { if (g_ed_row[e] > 0) g_ed_row[e]--; }
    else if (key == 0x101) { if (g_ed_row[e] + 1 < g_ed_nlines[e]) g_ed_row[e]++; }
    else if (key == 0x102) { if (g_ed_col[e] > 0) g_ed_col[e]--; }
    else if (key == 0x103) {
        int len = k_strlen(ed_line(e, g_ed_row[e]));
        if (g_ed_col[e] < len) g_ed_col[e]++;
    } else if (key == 8 || key == 127) {
        char *ln = ed_line(e, g_ed_row[e]);
        int len = k_strlen(ln);
        if (g_ed_col[e] > 0 && g_ed_col[e] <= len) {
            int i;
            for (i = g_ed_col[e] - 1; i < len; i++) ln[i] = ln[i + 1];
            g_ed_col[e]--;
            g_ed_dirty[e] = 1;
        }
    } else if (key == 10 || key == 13) {
        if (g_ed_nlines[e] < EDIT_ROWS) {
            int r;
            for (r = g_ed_nlines[e]; r > g_ed_row[e] + 1; r--) {
                k_strncpy(ed_line(e, r), ed_line(e, r - 1), EDIT_COLS);
            }
            char *cur = ed_line(e, g_ed_row[e]);
            k_strncpy(ed_line(e, g_ed_row[e] + 1), &cur[g_ed_col[e]], EDIT_COLS);
            cur[g_ed_col[e]] = 0;
            g_ed_nlines[e]++;
            g_ed_row[e]++;
            g_ed_col[e] = 0;
            g_ed_dirty[e] = 1;
        }
    } else if (key >= 32 && key < 127) {
        char *ln = ed_line(e, g_ed_row[e]);
        int len = k_strlen(ln);
        if (len < EDIT_COLS - 1) {
            int i;
            for (i = len; i >= g_ed_col[e]; i--) ln[i + 1] = ln[i];
            ln[g_ed_col[e]++] = key;
            g_ed_dirty[e] = 1;
        }
    }
    int len = k_strlen(ed_line(e, g_ed_row[e]));
    if (g_ed_col[e] > len) g_ed_col[e] = len;
}

/* -------------------------------------------------------------------------- */
/* Window Pool Management (Multi-Instance Spawn / Close / Focus)              */
/* -------------------------------------------------------------------------- */
static void wm_focus(int wid) {
    int pos = -1, i;
    for (i = 0; i < g_zcount; i++) if (g_zorder[i] == wid) { pos = i; break; }
    if (pos >= 0) {
        for (i = pos; i < g_zcount - 1; i++) g_zorder[i] = g_zorder[i + 1];
        g_zorder[g_zcount - 1] = wid;
    }
    g_focus_win = wid;
}

static int wm_spawn(int kind, int x, int y, int w, int h, const char *arg) {
    int wid = -1, i;
    for (i = 0; i < WM_MAX_WINS; i++) if (!g_win_used[i]) { wid = i; break; }
    if (wid < 0) return -1;

    int app = -1;
    char title[20];
    if (kind == W_TERM) {
        for (i = 0; i < WM_MAX_TERMS; i++) if (!g_term_used[i]) { app = i; break; }
        if (app < 0) return -1;
        g_term_used[app] = 1;
        int k;
        for (k = 0; k < TERM_CELLS; k++) g_term_buf[app * TERM_CELLS + k] = ' ';
        g_term_cx[app] = 0; g_term_cy[app] = 0;
        g_term_in_len[app] = 0; g_term_in[app * 48] = 0;
        k_strcpy(title, "Term #");
        title[6] = '1' + app; title[7] = 0;
    } else if (kind == W_EDIT) {
        for (i = 0; i < WM_MAX_EDITS; i++) if (!g_ed_used[i]) { app = i; break; }
        if (app < 0) return -1;
        g_ed_used[app] = 1;
        ed_load(app, arg ? arg : "/tmp/note.txt");
        k_strcpy(title, "Edit #");
        title[6] = '1' + app; title[7] = 0;
    } else if (kind == W_FILES) {
        for (i = 0; i < WM_MAX_FILES; i++) if (!g_fl_used[i]) { app = i; break; }
        if (app < 0) return -1;
        g_fl_used[app] = 1;
        k_strncpy(&g_fl_dir[app * 32], arg ? arg : "/src", 32);
        g_fl_sel[app] = 0;
        k_strcpy(title, "Files #");
        title[7] = '1' + app; title[8] = 0;
    } else if (kind == W_CALC) {
        for (i = 0; i < WM_MAX_CALCS; i++) if (!g_cl_used[i]) { app = i; break; }
        if (app < 0) return -1;
        g_cl_used[app] = 1;
        g_cl_acc[app] = 0; g_cl_cur[app] = 0; g_cl_op[app] = 0; g_cl_fresh[app] = 1;
        k_strcpy(title, "Calc #");
        title[6] = '1' + app; title[7] = 0;
    } else if (kind == W_SYS) {
        app = 0;
        k_strcpy(title, "SysMon");
    } else {
        return -1;
    }

    g_win_used[wid] = 1;
    g_win_kind[wid] = kind;
    g_win_app[wid]  = app;
    g_win_x[wid]    = x;
    g_win_y[wid]    = y;
    g_win_w[wid]    = w;
    g_win_h[wid]    = h;
    k_strncpy(&g_win_title[wid * 20], title, 20);
    g_zorder[g_zcount++] = wid;
    wm_focus(wid);
    return wid;
}

static void wm_close(int wid) {
    if (wid < 0 || wid >= WM_MAX_WINS || !g_win_used[wid]) return;
    int k = g_win_kind[wid], a = g_win_app[wid];
    if (k == W_TERM && a >= 0) g_term_used[a] = 0;
    else if (k == W_EDIT && a >= 0) g_ed_used[a] = 0;
    else if (k == W_FILES && a >= 0) g_fl_used[a] = 0;
    else if (k == W_CALC && a >= 0) g_cl_used[a] = 0;
    g_win_used[wid] = 0;
    int pos = -1, i;
    for (i = 0; i < g_zcount; i++) if (g_zorder[i] == wid) { pos = i; break; }
    if (pos >= 0) {
        for (i = pos; i < g_zcount - 1; i++) g_zorder[i] = g_zorder[i + 1];
        g_zcount--;
    }
    g_focus_win = (g_zcount > 0) ? g_zorder[g_zcount - 1] : -1;
}

/* -------------------------------------------------------------------------- */
/* Window Rendering                                                           */
/* -------------------------------------------------------------------------- */
static void wm_draw_term(int wid, int x, int y, int w, int h) {
    int t = g_win_app[wid];
    int bg = drv_rgb(10, 14, 22);
    int fg = drv_rgb(185, 245, 200);
    int pr = drv_rgb(110, 195, 255);
    drv_fb_rect(x + 2, y + 18, w - 4, h - 20, bg);

    int vis_rows = (h - 38) / 10;
    if (vis_rows > TERM_ROWS) vis_rows = TERM_ROWS;
    int vis_cols = (w - 12) / 8;
    if (vis_cols > TERM_COLS) vis_cols = TERM_COLS;
    int start_r = (g_term_cy[t] + 1 > vis_rows) ? (g_term_cy[t] + 1 - vis_rows) : 0;

    int r, c;
    for (r = 0; r < vis_rows; r++) {
        int sr = start_r + r;
        if (sr >= TERM_ROWS) break;
        char ln[48];
        for (c = 0; c < vis_cols; c++) ln[c] = g_term_buf[t * TERM_CELLS + sr * TERM_COLS + c];
        ln[vis_cols] = 0;
        drv_fb_text(x + 6, y + 22 + r * 10, ln, fg, bg);
    }

    int py = y + h - 16;
    drv_fb_rect(x + 2, py - 2, w - 4, 16, drv_rgb(18, 26, 40));
    drv_fb_text(x + 6, py + 2, "$", pr, drv_rgb(18, 26, 40));
    drv_fb_text(x + 18, py + 2, &g_term_in[t * 48], drv_rgb(255, 255, 255), drv_rgb(18, 26, 40));
    if (wid == g_focus_win) {
        drv_fb_rect(x + 18 + g_term_in_len[t] * 8, py + 2, 6, 8, drv_rgb(90, 245, 165));
    }
}

static void wm_draw_edit(int wid, int x, int y, int w, int h) {
    int e = g_win_app[wid];
    int bg = drv_rgb(18, 22, 32);
    int tb = drv_rgb(30, 40, 58);
    int fg = drv_rgb(235, 240, 250);
    int ln_col = drv_rgb(105, 130, 165);
    drv_fb_rect(x + 2, y + 18, w - 4, h - 20, bg);

    /* Toolbar: [SAVE] [NEW] filename + status */
    drv_fb_rect(x + 2, y + 18, w - 4, 16, tb);
    drv_fb_rect(x + 6, y + 20, 40, 12, drv_rgb(44, 118, 76));
    drv_fb_text(x + 10, y + 22, "SAVE", drv_rgb(255, 255, 255), drv_rgb(44, 118, 76));
    drv_fb_rect(x + 50, y + 20, 34, 12, drv_rgb(56, 78, 112));
    drv_fb_text(x + 54, y + 22, "NEW", drv_rgb(255, 255, 255), drv_rgb(56, 78, 112));
    drv_fb_text(x + 90, y + 22, &g_ed_path[e * 32], drv_rgb(255, 220, 115), tb);

    int vis_rows = (h - 54) / 10;
    if (vis_rows > EDIT_ROWS) vis_rows = EDIT_ROWS;
    int r;
    for (r = 0; r < vis_rows && r < g_ed_nlines[e]; r++) {
        int ry = y + 38 + r * 10;
        gui_draw_num(x + 6, ry, r + 1, ln_col, bg);
        drv_fb_text(x + 26, ry, ed_line(e, r), fg, bg);
        if (wid == g_focus_win && r == g_ed_row[e]) {
            drv_fb_rect(x + 26 + g_ed_col[e] * 8, ry, 2, 9, drv_rgb(95, 245, 175));
        }
    }

    int sy = y + h - 14;
    drv_fb_rect(x + 2, sy, w - 4, 12, tb);
    drv_fb_text(x + 6, sy + 2, g_ed_dirty[e] ? "MOD" : "OK ", drv_rgb(130, 235, 165), tb);
    drv_fb_text(x + 38, sy + 2, &g_ed_status[e * 24], drv_rgb(200, 215, 235), tb);
    drv_fb_text(x + w - 68, sy + 2, "Ctrl+S", ln_col, tb);
}

static void wm_draw_files(int wid, int x, int y, int w, int h) {
    int f = g_win_app[wid];
    int bg = drv_rgb(18, 24, 36);
    int tb = drv_rgb(30, 42, 64);
    drv_fb_rect(x + 2, y + 18, w - 4, h - 20, bg);
    drv_fb_rect(x + 2, y + 18, w - 4, 16, tb);
    drv_fb_rect(x + 6, y + 20, 24, 12, drv_rgb(60, 82, 118));
    drv_fb_text(x + 10, y + 22, "..", drv_rgb(255, 255, 255), drv_rgb(60, 82, 118));
    drv_fb_text(x + 36, y + 22, &g_fl_dir[f * 32], drv_rgb(255, 220, 115), tb);

    char name[20];
    mstat_t st;
    int idx = 0, vis = (h - 42) / 12;
    while (idx < vis && u_readdir(&g_fl_dir[f * 32], idx, name, &st) >= 0) {
        int ry = y + 38 + idx * 12;
        int rbg = (idx == g_fl_sel[f]) ? drv_rgb(44, 72, 118) : bg;
        int rfg = (st.type == FT_DIR) ? drv_rgb(115, 195, 255)
                : (st.type == FT_BIN) ? drv_rgb(100, 245, 165)
                : drv_rgb(235, 240, 250);
        drv_fb_rect(x + 4, ry, w - 8, 11, rbg);
        drv_fb_text(x + 8, ry + 2, (st.type == FT_DIR) ? "[D]" : (st.type == FT_BIN) ? "[X]" : "   ", rfg, rbg);
        drv_fb_text(x + 36, ry + 2, name, rfg, rbg);
        gui_draw_num(x + w - 44, ry + 2, st.size, drv_rgb(150, 170, 200), rbg);
        idx++;
    }
}

static void wm_draw_calc(int wid, int x, int y, int w, int h) {
    int c = g_win_app[wid];
    int bg = drv_rgb(20, 28, 42);
    drv_fb_rect(x + 2, y + 18, w - 4, h - 20, bg);
    drv_fb_rect(x + 8, y + 24, w - 16, 22, drv_rgb(10, 14, 22));
    gui_draw_num(x + 14, y + 31, g_cl_cur[c], drv_rgb(95, 245, 170), drv_rgb(10, 14, 22));

    const char *lbls = "789/456*123-C0=+";
    int bw = (w - 26) / 4;
    int bh = (h - 62) / 4;
    int r, col;
    for (r = 0; r < 4; r++) {
        for (col = 0; col < 4; col++) {
            int bx = x + 8 + col * (bw + 3);
            int by = y + 52 + r * (bh + 3);
            int ch = lbls[r * 4 + col];
            int bcol = (col == 3 || ch == '=') ? drv_rgb(52, 86, 140)
                     : (ch == 'C') ? drv_rgb(138, 48, 58)
                     : drv_rgb(38, 54, 78);
            drv_fb_rect(bx, by, bw, bh, bcol);
            drv_fb_char(bx + bw / 2 - 4, by + bh / 2 - 4, ch, drv_rgb(245, 250, 255), bcol);
        }
    }
}

static void wm_draw_sys(int x, int y, int w, int h) {
    int bg = drv_rgb(18, 24, 38);
    int fg = drv_rgb(225, 235, 250);
    int grn = drv_rgb(95, 245, 165);
    int ylw = drv_rgb(255, 215, 95);
    drv_fb_rect(x + 2, y + 18, w - 4, h - 20, bg);
    drv_fb_text(x + 8, y + 24, hw_is_64bit() ? "ARCH: MAYN64" : "ARCH: MAYN32", grn, bg);
    drv_fb_text(x + 8, y + 38, "SMP CORES:", fg, bg);
    gui_draw_num(x + 92, y + 38, hw_core_count(), ylw, bg);
    drv_fb_text(x + 8, y + 52, "WINDOWS:", fg, bg);
    gui_draw_num(x + 76, y + 52, g_zcount, ylw, bg);
    drv_fb_text(x + 8, y + 66, "SHRAM 16x4Kw:", ylw, bg);
    int b;
    for (b = 0; b < VMM_NUM_BANKS; b++) {
        int col = drv_rgb(60, 165, 95);
        if (g_bank_owner[b] == -2) col = drv_rgb(215, 85, 80);
        else if (g_bank_owner[b] == -1) col = drv_rgb(70, 140, 230);
        else if (g_bank_owner[b] > 0) col = drv_rgb(235, 185, 60);
        int bx = x + 8 + (b & 7) * 16;
        int by = y + 80 + (b >> 3) * 14;
        drv_fb_rect(bx, by, 13, 10, col);
    }
    drv_fb_text(x + 8, y + 114, "TILES:", ylw, bg);
    drv_fb_text(x + 8, y + 126, "SHRAM BLK DMA", fg, bg);
    drv_fb_text(x + 8, y + 138, "DIV FPU FB PS2", fg, bg);
    drv_fb_text(x + 8, y + 154, "SELF-HOSTED:", grn, bg);
    drv_fb_text(x + 8, y + 166, "/bin/cc as ld", fg, bg);
    drv_fb_text(x + 8, y + 178, "/bin/vi + GUI", fg, bg);
}

static void wm_render(void) {
    drv_fb_clear(g_wm_col_bg);

    /* Top Taskbar & Multi-Instance Launcher */
    drv_fb_rect(0, 0, g_wm_w, g_wm_bar_h, g_wm_col_bar);
    drv_fb_rect(0, g_wm_bar_h - 1, g_wm_w, 1, drv_rgb(64, 96, 148));
    drv_fb_text(6, 7, "MAYNIX", drv_rgb(110, 210, 255), g_wm_col_bar);

    const char *btns[7];
    btns[0] = "+TRM"; btns[1] = "+EDT"; btns[2] = "+FLS";
    btns[3] = "+CLC"; btns[4] = "+SYS"; btns[5] = "GMS"; btns[6] = "QUIT";
    int b;
    for (b = 0; b < 7; b++) {
        int bx = 64 + b * 44;
        int bcol = (b == 6) ? drv_rgb(142, 46, 56)
                 : (b == 5) ? drv_rgb(42, 124, 68)
                 : drv_rgb(44, 72, 114);
        drv_fb_rect(bx, 3, 40, 16, bcol);
        drv_fb_text(bx + 4, 7, btns[b], drv_rgb(245, 250, 255), bcol);
    }

    /* Open window tabs in taskbar */
    int tx = 376, zi;
    for (zi = 0; zi < g_zcount && tx + 52 < g_wm_w - 60; zi++) {
        int wid = g_zorder[zi];
        int tcol = (wid == g_focus_win) ? g_wm_col_acc : drv_rgb(36, 54, 82);
        drv_fb_rect(tx, 3, 52, 16, tcol);
        char lbl[7]; int k;
        for (k = 0; k < 6 && g_win_title[wid * 20 + k]; k++) lbl[k] = g_win_title[wid * 20 + k];
        lbl[k] = 0;
        drv_fb_text(tx + 3, 7, lbl, drv_rgb(245, 250, 255), tcol);
        tx += 55;
    }

    /* Resolution indicator on far right */
    gui_draw_num(g_wm_w - 60, 7, g_wm_w, drv_rgb(160, 190, 225), g_wm_col_bar);
    drv_fb_char(g_wm_w - 36, 7, 'x', drv_rgb(130, 160, 195), g_wm_col_bar);
    gui_draw_num(g_wm_w - 28, 7, g_wm_h, drv_rgb(160, 190, 225), g_wm_col_bar);

    /* Composite all open windows in Z-order */
    for (zi = 0; zi < g_zcount; zi++) {
        int wid = g_zorder[zi];
        if (!g_win_used[wid]) continue;
        int x = g_win_x[wid], y = g_win_y[wid], w = g_win_w[wid], h = g_win_h[wid];
        int focused = (wid == g_focus_win);
        int tbar = focused ? g_wm_col_acc : drv_rgb(42, 56, 78);
        int bdr  = focused ? drv_rgb(100, 165, 250) : drv_rgb(56, 72, 98);

        /* Drop shadow + frame + titlebar */
        drv_fb_rect(x + 3, y + 3, w, h, drv_rgb(8, 12, 20));
        drv_fb_rect(x, y, w, h, drv_rgb(22, 30, 46));
        drv_fb_rect(x + 1, y + 1, w - 2, 17, tbar);
        drv_fb_text(x + 6, y + 5, &g_win_title[wid * 20], drv_rgb(250, 252, 255), tbar);
        drv_fb_rect(x + w - 16, y + 3, 13, 13, drv_rgb(172, 52, 62));
        drv_fb_char(x + w - 13, y + 6, 'X', drv_rgb(255, 255, 255), drv_rgb(172, 52, 62));
        drv_fb_box(x, y, w, h, bdr);

        int kind = g_win_kind[wid];
        if (kind == W_TERM)       wm_draw_term(wid, x, y, w, h);
        else if (kind == W_EDIT)  wm_draw_edit(wid, x, y, w, h);
        else if (kind == W_FILES) wm_draw_files(wid, x, y, w, h);
        else if (kind == W_CALC)  wm_draw_calc(wid, x, y, w, h);
        else if (kind == W_SYS)   wm_draw_sys(x, y, w, h);

        /* Bottom-right corner resize handle grip */
        int gx = x + w - 10, gy = y + h - 10;
        int gc = focused ? drv_rgb(125, 185, 255) : drv_rgb(95, 115, 145);
        drv_fb_rect(gx + 6, gy + 2, 2, 6, gc);
        drv_fb_rect(gx + 2, gy + 6, 6, 2, gc);
        drv_fb_rect(gx + 3, gy + 3, 2, 2, gc);
    }

    if (g_games_menu) {
        int gx = 64 + 5 * 44;
        int gy = g_wm_bar_h + 2;
        int gbg = drv_rgb(24, 42, 64);
        drv_fb_rect(gx, gy, 116, 104, gbg);
        drv_fb_box(gx, gy, 116, 104, drv_rgb(90, 210, 120));
        drv_fb_text(gx + 8, gy + 7,  "Flappy Bird", drv_rgb(255, 224, 96), gbg);
        drv_fb_text(gx + 8, gy + 27, "Snake",       drv_rgb(110, 245, 130), gbg);
        drv_fb_text(gx + 8, gy + 47, "Minesweeper", drv_rgb(255, 140, 140), gbg);
        drv_fb_text(gx + 8, gy + 67, "Solitaire",   drv_rgb(140, 210, 255), gbg);
        drv_fb_text(gx + 8, gy + 87, "Spider 4-S",  drv_rgb(235, 175, 255), gbg);
    }

    drv_fb_present();
}

/* -------------------------------------------------------------------------- */
/* Click Handlers                                                             */
/* -------------------------------------------------------------------------- */
static void wm_calc_press(int c, int ch) {
    if (ch >= '0' && ch <= '9') {
        if (g_cl_fresh[c]) { g_cl_cur[c] = ch - '0'; g_cl_fresh[c] = 0; }
        else g_cl_cur[c] = g_cl_cur[c] * 10 + (ch - '0');
    } else if (ch == 'C') {
        g_cl_acc[c] = 0; g_cl_cur[c] = 0; g_cl_op[c] = 0; g_cl_fresh[c] = 1;
    } else if (ch == '+' || ch == '-' || ch == '*' || ch == '/') {
        g_cl_acc[c] = g_cl_cur[c]; g_cl_op[c] = ch; g_cl_fresh[c] = 1;
    } else if (ch == '=') {
        if (g_cl_op[c] == '+') g_cl_cur[c] = g_cl_acc[c] + g_cl_cur[c];
        else if (g_cl_op[c] == '-') g_cl_cur[c] = g_cl_acc[c] - g_cl_cur[c];
        else if (g_cl_op[c] == '*') g_cl_cur[c] = g_cl_acc[c] * g_cl_cur[c];
        else if (g_cl_op[c] == '/' && g_cl_cur[c] != 0) g_cl_cur[c] = drv_sdiv(g_cl_acc[c], g_cl_cur[c]);
        g_cl_op[c] = 0; g_cl_fresh[c] = 1;
    }
}

static void wm_handle_click(int wid, int mx, int my) {
    int x = g_win_x[wid], y = g_win_y[wid], w = g_win_w[wid], h = g_win_h[wid];
    int kind = g_win_kind[wid];

    if (kind == W_EDIT) {
        int e = g_win_app[wid];
        if (my >= y + 18 && my < y + 34) {
            if (mx >= x + 6 && mx < x + 46) ed_save(e);
            else if (mx >= x + 50 && mx < x + 84) ed_load(e, "/tmp/new.txt");
        } else if (my >= y + 38 && my < y + h - 14) {
            int row = (my - (y + 38)) / 10;
            int col = (mx - (x + 26)) / 8;
            if (row >= 0 && row < g_ed_nlines[e]) {
                g_ed_row[e] = row;
                int len = k_strlen(ed_line(e, row));
                g_ed_col[e] = (col < 0) ? 0 : (col > len ? len : col);
            }
        }
    } else if (kind == W_FILES) {
        int f = g_win_app[wid];
        if (my >= y + 18 && my < y + 34 && mx >= x + 6 && mx < x + 30) {
            k_strcpy(&g_fl_dir[f * 32], "/");
            g_fl_sel[f] = 0;
            return;
        }
        if (my >= y + 38) {
            int row = (my - (y + 38)) / 12;
            char name[20]; mstat_t st;
            if (u_readdir(&g_fl_dir[f * 32], row, name, &st) >= 0) {
                g_fl_sel[f] = row;
                char full[48];
                k_strncpy(full, &g_fl_dir[f * 32], 32);
                int fl = k_strlen(full);
                if (fl > 0 && full[fl - 1] != '/') { full[fl++] = '/'; full[fl] = 0; }
                int k = 0;
                while (name[k] && fl < 47) full[fl++] = name[k++];
                full[fl] = 0;
                if (st.type == FT_DIR) {
                    k_strncpy(&g_fl_dir[f * 32], full, 32);
                    g_fl_sel[f] = 0;
                } else if (st.type == FT_FILE) {
                    wm_spawn(W_EDIT, 160 + g_zcount * 12, 48 + g_zcount * 12, 306, 210, full);
                } else if (st.type == FT_BIN) {
                    /* Run executable in first open terminal */
                    int ti;
                    for (ti = 0; ti < WM_MAX_TERMS; ti++) {
                        if (g_term_used[ti]) { term_exec_slot(ti, full); break; }
                    }
                }
            }
        }
    } else if (kind == W_CALC) {
        int c = g_win_app[wid];
        int bw = (w - 26) / 4;
        int bh = (h - 62) / 4;
        if (mx >= x + 8 && my >= y + 52) {
            int col = (mx - (x + 8)) / (bw + 3);
            int row = (my - (y + 52)) / (bh + 3);
            if (col >= 0 && col < 4 && row >= 0 && row < 4) {
                const char *lbls = "789/456*123-C0=+";
                wm_calc_press(c, lbls[row * 4 + col]);
            }
        }
    }
}

/* -------------------------------------------------------------------------- */
/* Main WM Entry Point                                                        */
/* -------------------------------------------------------------------------- */
int cmd_wm(int interactive) {
    wm_load_config();
    drv_fb_set_mode(g_wm_w, g_wm_h);
    g_wm_w = drv_fb_width();
    g_wm_h = drv_fb_height();

    int i;
    for (i = 0; i < WM_MAX_WINS; i++) g_win_used[i] = 0;
    for (i = 0; i < WM_MAX_TERMS; i++) g_term_used[i] = 0;
    for (i = 0; i < WM_MAX_EDITS; i++) g_ed_used[i] = 0;
    for (i = 0; i < WM_MAX_FILES; i++) g_fl_used[i] = 0;
    for (i = 0; i < WM_MAX_CALCS; i++) g_cl_used[i] = 0;
    g_zcount = 0;
    g_focus_win = -1;
    g_drag_win = -1;
    g_resize_win = -1;
    g_games_menu = 0;

    /* Default spacious multi-window layout adapted to current resolution */
    int top_y = g_wm_bar_h + 6;
    int half_w = (g_wm_w - 24) / 2;
    int half_h = (g_wm_h - top_y - 16) / 2;
    int w_term = wm_spawn(W_TERM,  8,          top_y,          half_w, half_h, (const char *)0);
    wm_spawn(W_EDIT,  16 + half_w, top_y,          half_w, half_h, "/etc/wm.conf");
    wm_spawn(W_FILES, 8,          top_y + half_h + 8, half_w, half_h, "/src");
    int qtr_w = (half_w - 8) / 2;
    wm_spawn(W_CALC,  16 + half_w, top_y + half_h + 8, qtr_w, half_h, (const char *)0);
    wm_spawn(W_SYS,   24 + half_w + qtr_w, top_y + half_h + 8, qtr_w, half_h, (const char *)0);

    if (w_term >= 0) {
        int t = g_win_app[w_term];
        term_exec_slot(t, "uname");
        term_exec_slot(t, "ls /src");
        wm_focus(w_term);
    }

    wm_render();

    if (!interactive) {
        u_printf("wm: %dx%d multi-instance desktop (%d windows + editor)\n", g_wm_w, g_wm_h, g_zcount);
        return 0;
    }

    int cascade = 0;
    while (1) {
        int ev = drv_ps2_wait();
        int et = (ev >> 24) & 255;
        if (et == 6) break; /* EV_QUIT */

        if (et == 1) { /* EV_KEY_DOWN */
            int key = ev & 0xFFFF;
            if (key == 27) break;
            if (g_focus_win >= 0 && g_win_kind[g_focus_win] == W_TERM) {
                int t = g_win_app[g_focus_win];
                if (key == 10 || key == 13) {
                    g_term_in[t * 48 + g_term_in_len[t]] = 0;
                    if (g_term_in_len[t] > 0) term_exec_slot(t, &g_term_in[t * 48]);
                    g_term_in_len[t] = 0;
                    g_term_in[t * 48] = 0;
                } else if ((key == 8 || key == 127) && g_term_in_len[t] > 0) {
                    g_term_in_len[t]--;
                    g_term_in[t * 48 + g_term_in_len[t]] = 0;
                } else if (key >= 32 && key < 127 && g_term_in_len[t] < 46) {
                    g_term_in[t * 48 + g_term_in_len[t]++] = key;
                    g_term_in[t * 48 + g_term_in_len[t]] = 0;
                }
            } else if (g_focus_win >= 0 && g_win_kind[g_focus_win] == W_EDIT) {
                ed_handle_key(g_win_app[g_focus_win], key);
            }
            wm_render();
        } else if (et == 3) { /* EV_MOUSE_DOWN */
            int mx = ev & 4095;
            int my = (ev >> 12) & 4095;
            if (g_games_menu) {
                int gx = 64 + 5 * 44;
                int gy = g_wm_bar_h + 2;
                g_games_menu = 0;
                if (mx >= gx && mx < gx + 116 && my >= gy && my < gy + 104) {
                    int gi = (my - gy) / 20;
                    if (gi == 0) sh_exec_line("/bin/flappy");
                    else if (gi == 1) sh_exec_line("/bin/snake");
                    else if (gi == 2) sh_exec_line("/bin/mines");
                    else if (gi == 3) sh_exec_line("/bin/solitaire");
                    else if (gi == 4) sh_exec_line("/bin/spider");
                    wm_render();
                    continue;
                }
            }
            if (my < g_wm_bar_h) {
                if (mx >= 64 && mx < 64 + 7 * 44) {
                    int b = (mx - 64) / 44;
                    int ox = 40 + (cascade & 7) * 20;
                    int oy = g_wm_bar_h + 16 + (cascade & 7) * 16;
                    cascade++;
                    if (b == 0) wm_spawn(W_TERM,  ox, oy, 306, 210, (const char *)0);
                    else if (b == 1) wm_spawn(W_EDIT,  ox, oy, 306, 210, "/tmp/note.txt");
                    else if (b == 2) wm_spawn(W_FILES, ox, oy, 260, 210, "/");
                    else if (b == 3) wm_spawn(W_CALC,  ox, oy, 152, 210, (const char *)0);
                    else if (b == 4) wm_spawn(W_SYS,   ox, oy, 160, 210, (const char *)0);
                    else if (b == 5) g_games_menu = 1;
                    else if (b == 6) break;
                } else if (mx >= 376) {
                    int ti = (mx - 376) / 55;
                    if (ti >= 0 && ti < g_zcount) wm_focus(g_zorder[ti]);
                }
                wm_render();
                continue;
            }
            int hit = -1, zi;
            for (zi = g_zcount - 1; zi >= 0; zi--) {
                int wid = g_zorder[zi];
                if (mx >= g_win_x[wid] && mx < g_win_x[wid] + g_win_w[wid] &&
                    my >= g_win_y[wid] && my < g_win_y[wid] + g_win_h[wid]) {
                    hit = wid; break;
                }
            }
            if (hit >= 0) {
                wm_focus(hit);
                if (my < g_win_y[hit] + 18) {
                    if (mx >= g_win_x[hit] + g_win_w[hit] - 18) {
                        wm_close(hit);
                    } else {
                        g_drag_win = hit;
                        g_drag_ox = mx - g_win_x[hit];
                        g_drag_oy = my - g_win_y[hit];
                    }
                } else if (mx >= g_win_x[hit] + g_win_w[hit] - 14 &&
                           my >= g_win_y[hit] + g_win_h[hit] - 14) {
                    g_resize_win = hit;
                    g_resize_mx  = mx;
                    g_resize_my  = my;
                    g_resize_ow  = g_win_w[hit];
                    g_resize_oh  = g_win_h[hit];
                } else {
                    wm_handle_click(hit, mx, my);
                }
                wm_render();
            }
        } else if (et == 5 && (g_drag_win >= 0 || g_resize_win >= 0)) { /* EV_MOUSE_MOVE */
            int mx = ev & 4095;
            int my = (ev >> 12) & 4095;
            if (g_drag_win >= 0) {
                int nx = mx - g_drag_ox;
                int ny = my - g_drag_oy;
                if (nx < 0) nx = 0;
                if (ny < g_wm_bar_h) ny = g_wm_bar_h;
                g_win_x[g_drag_win] = nx;
                g_win_y[g_drag_win] = ny;
            } else if (g_resize_win >= 0) {
                int nw = g_resize_ow + (mx - g_resize_mx);
                int nh = g_resize_oh + (my - g_resize_my);
                if (nw < 140) nw = 140;
                if (nh < 120) nh = 120;
                if (g_win_x[g_resize_win] + nw > g_wm_w) nw = g_wm_w - g_win_x[g_resize_win];
                if (g_win_y[g_resize_win] + nh > g_wm_h) nh = g_wm_h - g_win_y[g_resize_win];
                g_win_w[g_resize_win] = nw;
                g_win_h[g_resize_win] = nh;
            }
            wm_render();
        } else if (et == 4) { /* EV_MOUSE_UP */
            g_drag_win = -1;
            g_resize_win = -1;
        }
    }
    return 0;
}
