/* ============================================================================
 * MAYNIX Standalone Windowed File Browser (`apps/files.c` -> `/bin/files`)
 *   Uses `<libc/wm.h>` for a real draggable, resizable WM window!
 * ============================================================================ */

#include "../include/libc/wm.h"

#define MAX_ENT 24

static char g_dir[64];
static char g_names[MAX_ENT * 20];
static int  g_types[MAX_ENT];
static int  g_sizes[MAX_ENT];
static int  g_count;
static int  g_sel;
static int  g_prev_sel;
static int  g_full_redraw;

static void s_cpy(char *d, const char *s, int cap) {
    int i = 0; while (s[i] && i < cap - 1) { d[i] = s[i]; i++; } d[i] = 0;
}
static int s_len(const char *s) { int n = 0; while (s[n]) n++; return n; }

static void fl_scan(void) {
    g_count = 0; g_sel = 0; g_prev_sel = 0; g_full_redraw = 1;
    int idx = 0;
    while (g_count < MAX_ENT) {
        char nm[20];
        int meta = syscall(SYS_READDIR, (int)g_dir, idx, (int)nm);
        if (meta < 0) break;
        s_cpy(&g_names[g_count * 20], nm, 20);
        g_types[g_count] = meta & 7;
        g_sizes[g_count] = (meta >> 3) & 0xFFFF;
        g_count++;
        idx++;
    }
}

static void fl_up(void) {
    int len = s_len(g_dir);
    if (len <= 1) return;
    int i = len - 1;
    while (i > 0 && g_dir[i] != '/') i--;
    if (i == 0) { g_dir[0] = '/'; g_dir[1] = 0; }
    else g_dir[i] = 0;
    fl_scan();
}

static void fl_enter(int row) {
    if (row < 0 || row >= g_count) return;
    if (g_types[row] == 2) {
        int len = s_len(g_dir);
        if (len > 1 && len < 62) { g_dir[len++] = '/'; g_dir[len] = 0; }
        const char *nm = &g_names[row * 20];
        int k = 0;
        while (nm[k] && len < 63) g_dir[len++] = nm[k++];
        g_dir[len] = 0;
        fl_scan();
    }
}

static void fl_draw_row(int i, int w, int bg, int wht) {
    int ry = 26 + i * 13;
    int rbg = (i == g_sel) ? rgb(40, 74, 126) : bg;
    wm_rect(4, ry - 1, w - 8, 12, rbg);
    int t = g_types[i];
    int tc = (t == 2) ? rgb(110, 200, 255) : ((t == 4) ? rgb(110, 245, 140) : wht);
    const char *tl = (t == 2) ? "<DIR>" : ((t == 4) ? "<BIN>" : ((t == 3) ? "<DEV>" : "FILE "));
    wm_text(8, ry, tl, tc, rbg);
    wm_text(58, ry, &g_names[i * 20], tc, rbg);
    wm_int(w - 64, ry, g_sizes[i], rgb(180, 204, 230), rbg);
}

static void fl_draw(int wid) {
    wm_begin_draw(wid);
    if (wm_skip_draw()) { wm_end_draw(wid); return; }
    int w = wm_width(), h = wm_height();
    int bg = rgb(16, 22, 34);
    int tb = rgb(26, 38, 60);
    int wht = rgb(240, 246, 255);
    int max_r = sdiv(h - 42, 13);

    if (wm_needs_full_redraw()) g_full_redraw = 1;

    if (g_full_redraw) {
        wm_clear(bg);
        wm_rect(0, 0, w, 22, tb);
        wm_rect(4, 3, 32, 16, rgb(48, 86, 140));
        wm_text(10, 7, "UP", wht, rgb(48, 86, 140));
        wm_text(44, 7, g_dir, rgb(255, 224, 96), tb);
        int i;
        for (i = 0; i < g_count && i < max_r; i++) fl_draw_row(i, w, bg, wht);
        wm_rect(0, h - 16, w, 16, tb);
        wm_text(6, h - 12, "Items:", rgb(180, 200, 224), tb);
        wm_int(60, h - 12, g_count, rgb(120, 245, 165), tb);
    } else {
        if (g_prev_sel != g_sel && g_prev_sel >= 0 && g_prev_sel < g_count && g_prev_sel < max_r) {
            fl_draw_row(g_prev_sel, w, bg, wht);
        }
        if (g_sel >= 0 && g_sel < g_count && g_sel < max_r) {
            fl_draw_row(g_sel, w, bg, wht);
        }
    }

    g_full_redraw = 0;
    g_prev_sel = g_sel;
    wm_end_draw(wid);
}

int main(void) {
    int demo = 0;
    s_cpy(g_dir, "/", 64);
    if (u_argc() > 1) {
        char *a1 = (char *)u_argv(1);
        if (a1 && a1[0] == '-' && a1[1] == 'd') demo = 1;
        else if (a1) s_cpy(g_dir, a1, 64);
    }

    fl_scan();
    int wid = wm_create("File Browser", 380, 320);
    if (wid < 0) return 1;

    fl_draw(wid);
    if (demo) {
        puts("files: windowed <libc/wm.h> demo frame OK\n");
        wm_destroy(wid);
        return 0;
    }

    while (1) {
        int ev = wm_wait_event(wid);
        int et = ev_type(ev);
        if (et == WM_EV_CLOSE) break;
        if (et == WM_EV_REDRAW) { g_full_redraw = 1; fl_draw(wid); continue; }
        if (et == WM_EV_KEY) {
            int k = ev_key(ev);
            if (k == 'q' || k == 'Q' || k == KEY_ESC) break;
            if (k == KEY_UP && g_sel > 0) { g_sel--; fl_draw(wid); }
            else if (k == KEY_DOWN && g_sel + 1 < g_count) { g_sel++; fl_draw(wid); }
            else if (k == 10 || k == 13) { fl_enter(g_sel); fl_draw(wid); }
            else if (k == 8 || k == 127) { fl_up(); fl_draw(wid); }
        } else if (et == WM_EV_MOUSE_DOWN) {
            int mx = ev_mx(ev), my = ev_my(ev);
            if (my < 22 && mx >= 4 && mx < 36) { fl_up(); fl_draw(wid); }
            else if (my >= 26) {
                int row = sdiv(my - 26, 13);
                if (row >= 0 && row < g_count) {
                    if (row == g_sel) fl_enter(row);
                    else g_sel = row;
                    fl_draw(wid);
                }
            }
        }
    }
    wm_destroy(wid);
    return 0;
}
