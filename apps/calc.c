/* ============================================================================
 * MAYNIX Standalone Windowed Calculator (`apps/calc.c` -> `/bin/calc`)
 *   Uses `<libc/wm.h>` for a real draggable, resizable WM window + HW DIV!
 * ============================================================================ */

#include "../include/libc/wm.h"

static int g_acc;
static int g_cur;
static int g_op;
static int g_fresh;
static int g_hist[6];
static int g_hist_n;
static int g_full_redraw;

static void calc_push_hist(int v) {
    if (g_hist_n < 6) g_hist[g_hist_n++] = v;
    else {
        int i;
        for (i = 0; i < 5; i++) g_hist[i] = g_hist[i + 1];
        g_hist[5] = v;
    }
}

static void calc_press(int ch) {
    if (ch >= '0' && ch <= '9') {
        if (g_fresh) { g_cur = ch - '0'; g_fresh = 0; }
        else g_cur = g_cur * 10 + (ch - '0');
    } else if (ch == 'C' || ch == 'c') {
        g_acc = 0; g_cur = 0; g_op = 0; g_fresh = 1;
    } else if (ch == 'N') {
        g_cur = -g_cur;
    } else if (ch == 8 || ch == 127) {
        g_cur = sdiv(g_cur, 10);
    } else if (ch == '+' || ch == '-' || ch == '*' || ch == '/' || ch == '%') {
        g_acc = g_cur; g_op = ch; g_fresh = 1;
    } else if (ch == '=' || ch == 10 || ch == 13) {
        if (g_op == '+') g_cur = g_acc + g_cur;
        else if (g_op == '-') g_cur = g_acc - g_cur;
        else if (g_op == '*') g_cur = g_acc * g_cur;
        else if (g_op == '/' && g_cur != 0) g_cur = sdiv(g_acc, g_cur);
        else if (g_op == '%' && g_cur != 0) g_cur = smod(g_acc, g_cur);
        calc_push_hist(g_cur);
        g_op = 0; g_fresh = 1;
    }
}

static void calc_draw_display(int w) {
    wm_rect(10, 10, w - 20, 44, rgb(10, 16, 26));
    wm_box(10, 10, w - 20, 44, rgb(56, 92, 140));
    if (g_op) {
        wm_int(18, 16, g_acc, rgb(140, 170, 205), rgb(10, 16, 26));
        wm_char(w - 28, 16, g_op, rgb(255, 210, 96), rgb(10, 16, 26));
    }
    wm_int(18, 36, g_cur, rgb(100, 248, 168), rgb(10, 16, 26));
}

static void calc_draw_keypad(int w, int h) {
    int c_wht = rgb(245, 250, 255);
    const char *keys = "789/456*123-C0=+N%< ";
    int kw = sdiv(w - 38, 4);
    int kh = sdiv(h - 90, 5);
    int r, c;
    for (r = 0; r < 5; r++) {
        for (c = 0; c < 4; c++) {
            int ch = keys[r * 4 + c];
            if (ch == ' ') continue;
            int kx = 10 + c * (kw + 6);
            int ky = 64 + r * (kh + 4);
            int col = (c == 3 || ch == '=' || ch == '%') ? rgb(52, 92, 152)
                    : (ch == 'C') ? rgb(152, 48, 58)
                    : rgb(38, 54, 80);
            wm_rect(kx, ky, kw, kh, col);
            wm_box(kx, ky, kw, kh, rgb(86, 118, 166));
            if (ch == 'N') wm_text(kx + 8, ky + (kh >> 1) - 4, "+/-", c_wht, col);
            else if (ch == '<') wm_text(kx + 8, ky + (kh >> 1) - 4, "DEL", c_wht, col);
            else wm_char(kx + (kw >> 1) - 4, ky + (kh >> 1) - 4, ch, c_wht, col);
        }
    }
}

static void calc_draw(int wid) {
    wm_begin_draw(wid);
    if (wm_skip_draw()) { wm_end_draw(wid); return; }
    int w = wm_width(), h = wm_height();
    int c_pan = rgb(22, 32, 48);
    if (wm_needs_full_redraw()) g_full_redraw = 1;
    if (g_full_redraw) {
        wm_clear(c_pan);
        calc_draw_display(w);
        calc_draw_keypad(w, h);
        g_full_redraw = 0;
    } else {
        calc_draw_display(w);
    }
    wm_end_draw(wid);
}

int main(void) {
    int demo = 0;
    if (sys_argc() > 1) {
        char *a1 = (char *)sys_argv(1);
        if (a1 && a1[0] == '-' && a1[1] == 'd') demo = 1;
    }
    g_acc = 0; g_cur = 0; g_op = 0; g_fresh = 1; g_hist_n = 0;
    g_full_redraw = 1;

    int wid = wm_create("Calculator", 260, 320);
    if (wid < 0) return 1;

    if (demo) {
        calc_press('1'); calc_press('0'); calc_press('0'); calc_press('0');
        calc_press('/'); calc_press('2'); calc_press('3'); calc_press('=');
        calc_draw(wid);
        puts("calc: windowed <libc/wm.h> demo frame OK\n");
        wm_destroy(wid);
        return 0;
    }

    calc_draw(wid);
    const char *keys = "789/456*123-C0=+N%< ";
    while (1) {
        int ev = wm_wait_event(wid);
        int et = ev_type(ev);
        if (et == WM_EV_CLOSE) break;
        if (et == WM_EV_REDRAW) { g_full_redraw = 1; calc_draw(wid); continue; }
        if (et == WM_EV_KEY) {
            int k = ev_key(ev);
            if (k == 'q' || k == 'Q' || k == KEY_ESC) break;
            calc_press(k);
            calc_draw(wid);
        } else if (et == WM_EV_MOUSE_DOWN) {
            int mx = ev_mx(ev), my = ev_my(ev);
            int kw = sdiv(wm_width() - 38, 4);
            int kh = sdiv(wm_height() - 90, 5);
            if (mx >= 10 && my >= 64) {
                int col = sdiv(mx - 10, kw + 6);
                int row = sdiv(my - 64, kh + 4);
                if (col >= 0 && col < 4 && row >= 0 && row < 5) {
                    int ch = keys[row * 4 + col];
                    if (ch == '<') calc_press(8);
                    else if (ch != ' ') calc_press(ch);
                    calc_draw(wid);
                }
            }
        }
    }
    wm_destroy(wid);
    return 0;
}
