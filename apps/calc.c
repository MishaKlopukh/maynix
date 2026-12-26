/* ============================================================================
 * MAYNIX Standalone Graphical Calculator (`apps/calc.c` -> `/bin/calc`)
 *   Hardware-divider powered desktop calculator with history tape.
 *   Controls: Mouse Click or Keyboard (0-9, +, -, *, /, %, =, C), Q/ESC = Quit
 * ============================================================================ */

#include "../include/libc/gfx.h"

#define W_SCR 640
#define H_SCR 480
#define HUD_H 28

static int g_acc;
static int g_cur;
static int g_op;
static int g_fresh;
static int g_hist[8];
static int g_hist_n;

static void calc_push_hist(int v) {
    if (g_hist_n < 8) {
        g_hist[g_hist_n++] = v;
    } else {
        int i;
        for (i = 0; i < 7; i++) g_hist[i] = g_hist[i + 1];
        g_hist[7] = v;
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

static void calc_draw(void) {
    int c_bg  = rgb(16, 24, 38);
    int c_hud = rgb(26, 40, 64);
    int c_pan = rgb(24, 34, 52);
    int c_wht = rgb(245, 250, 255);

    gfx_clear(c_bg);
    gfx_rect(0, 0, W_SCR, HUD_H, c_hud);
    gfx_text(12, 10, "MAYNIX CALCULATOR (HW DIV)", rgb(110, 215, 255), c_hud);
    gfx_text(440, 10, "0-9 +-*/%= C:Clr Q:Quit", rgb(180, 200, 224), c_hud);

    /* Main Calculator Body */
    int bx = 80, by = 54, bw = 280, bh = 376;
    gfx_rect(bx, by, bw, bh, c_pan);
    gfx_box(bx, by, bw, bh, rgb(70, 112, 175));

    /* Display Screen */
    gfx_rect(bx + 14, by + 16, bw - 28, 54, rgb(10, 16, 26));
    gfx_box(bx + 14, by + 16, bw - 28, 54, rgb(56, 92, 140));
    if (g_op) {
        gfx_int(bx + 24, by + 24, g_acc, rgb(140, 170, 205), rgb(10, 16, 26));
        gfx_char(bx + bw - 34, by + 24, g_op, rgb(255, 210, 96), rgb(10, 16, 26));
    }
    gfx_int(bx + 24, by + 46, g_cur, rgb(100, 248, 168), rgb(10, 16, 26));

    /* 4x5 Keypad */
    const char *keys = "789/456*123-C0=+N%< ";
    int kw = 58, kh = 50, r, c;
    for (r = 0; r < 5; r++) {
        for (c = 0; c < 4; c++) {
            int ch = keys[r * 4 + c];
            if (ch == ' ') continue;
            int kx = bx + 14 + c * (kw + 6);
            int ky = by + 84 + r * (kh + 6);
            int col = (c == 3 || ch == '=' || ch == '%') ? rgb(52, 92, 152)
                    : (ch == 'C') ? rgb(152, 48, 58)
                    : rgb(38, 54, 80);
            gfx_rect(kx, ky, kw, kh, col);
            gfx_box(kx, ky, kw, kh, rgb(86, 118, 166));
            if (ch == 'N') gfx_text(kx + 18, ky + 21, "+/-", c_wht, col);
            else if (ch == '<') gfx_text(kx + 18, ky + 21, "DEL", c_wht, col);
            else gfx_char(kx + 25, ky + 21, ch, c_wht, col);
        }
    }

    /* History Tape Panel */
    int hx = 390, hy = 54, hw = 175, hh = 376;
    gfx_rect(hx, hy, hw, hh, c_pan);
    gfx_box(hx, hy, hw, hh, rgb(64, 98, 150));
    gfx_text(hx + 14, hy + 14, "HISTORY TAPE", rgb(255, 220, 96), c_pan);
    gfx_rect(hx + 10, hy + 30, hw - 20, 1, rgb(64, 98, 150));
    int i;
    for (i = 0; i < g_hist_n; i++) {
        gfx_text(hx + 14, hy + 44 + i * 24, "=", rgb(130, 165, 205), c_pan);
        gfx_int(hx + 32, hy + 44 + i * 24, g_hist[i], rgb(120, 245, 175), c_pan);
    }

    gfx_present();
}

int main(void) {
    int demo = 0;
    if (sys_argc() > 1) {
        char *a1 = (char *)sys_argv(1);
        if (a1 && a1[0] == '-' && a1[1] == 'd') demo = 1;
    }

    if (gfx_width() < W_SCR || gfx_height() < H_SCR) gfx_set_mode(W_SCR, H_SCR);
    g_acc = 0; g_cur = 0; g_op = 0; g_fresh = 1; g_hist_n = 0;

    if (demo) {
        calc_press('1'); calc_press('0'); calc_press('0'); calc_press('0');
        calc_press('/'); calc_press('2'); calc_press('3'); calc_press('=');
        calc_draw();
        puts("calc: 640x480 demo frame OK\n");
        return 0;
    }

    calc_draw();
    const char *keys = "789/456*123-C0=+N%< ";
    while (1) {
        int ev = ps2_wait();
        int et = ev_type(ev);
        if (et == EV_QUIT) return 0;
        if (et == EV_KEY_DOWN) {
            int k = ev_key(ev);
            if (k == 'q' || k == 'Q' || k == KEY_ESC) return 0;
            calc_press(k);
            calc_draw();
        } else if (et == EV_MOUSE_DOWN) {
            int mx = ev_mx(ev), my = ev_my(ev);
            if (mx >= 94 && mx < 350 && my >= 138 && my < 418) {
                int col = sdiv(mx - 94, 64);
                int row = sdiv(my - 138, 56);
                if (col >= 0 && col < 4 && row >= 0 && row < 5) {
                    int ch = keys[row * 4 + col];
                    if (ch == '<') calc_press(8);
                    else if (ch != ' ') calc_press(ch);
                    calc_draw();
                }
            }
        }
    }
    return 0;
}
