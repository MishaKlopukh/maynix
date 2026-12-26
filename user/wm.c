/* ============================================================================
 * MAYNIX Lightweight Graphical Window Manager (`user/wm.c`)
 *
 *   Decoupled Unix Desktop Architecture:
 *     - Configurable resolution & theme via `/etc/wm.conf` (default 640x480)
 *     - Multi-instance Terminal Emulators (`+TRM`) with drag & resize
 *     - Launches REAL standalone on-disk MEX2 graphical apps from `/bin/`:
 *         * EDT -> `/bin/edit`   (Graphical Text Editor)
 *         * FLS -> `/bin/files`  (Graphical File Browser)
 *         * CLC -> `/bin/calc`   (HW-Divider Calculator)
 *         * SYS -> `/bin/sysmon` (Live Hardware Topology & Storage Monitor)
 *         * GMS -> `/bin/flappy`, `/bin/snake`, `/bin/mines`,
 *                  `/bin/solitaire`, `/bin/spider`
 *     - Supports concurrent execution on an AP core via `wm -i &` so Core 0
 *       keeps the UART console live at the same time!
 * ============================================================================ */

#include "wm.h"
#include "coreutils.h"
#include "sh.h"
#include "../include/maynix/hw.h"
#include "../include/libc/stdio.h"
#include "../include/libc/unistd.h"
#include "../include/libc/stdlib.h"
#include "../include/libc/string.h"
#include "../kernel/io.h"
#include "../drivers/fb.h"
#include "../drivers/smp.h"

#define WM_MAX_WINS   6
#define WM_MAX_TERMS  3
#define TERM_COLS     48
#define TERM_ROWS     20
#define TERM_CELLS    960 /* 48 * 20 */

static int g_wm_w;
static int g_wm_h;
static int g_wm_bar_h;
static int g_wm_col_bg;
static int g_wm_col_bar;
static int g_wm_col_acc;

static int  g_win_used[WM_MAX_WINS];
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
static int  g_wm_bg_running;
static int  g_wm_bank = -1;
static int  g_wm_cascade;

/* Terminal buffers live in a dynamically allocated 4Kw SHRAM bank! */
static int   g_term_used[WM_MAX_TERMS];
static char *g_term_buf;
static char *g_wm_io_tmp;
static int   g_term_cx[WM_MAX_TERMS];
static int   g_term_cy[WM_MAX_TERMS];
static char  g_term_in[WM_MAX_TERMS * 48];
static int   g_term_in_len[WM_MAX_TERMS];
static int   g_active_term_slot;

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
        if (k_strncmp(ln, "width=", 6) == 0)        g_wm_w = u_strtol(&ln[6], 0);
        else if (k_strncmp(ln, "height=", 7) == 0)  g_wm_h = u_strtol(&ln[7], 0);
        else if (k_strncmp(ln, "taskbar=", 8) == 0) g_wm_bar_h = u_strtol(&ln[8], 0);
        else if (k_strncmp(ln, "bg=", 3) == 0)      g_wm_col_bg = u_strtol(&ln[3], 0);
        else if (k_strncmp(ln, "bar=", 4) == 0)     g_wm_col_bar = u_strtol(&ln[4], 0);
        else if (k_strncmp(ln, "accent=", 7) == 0)  g_wm_col_acc = u_strtol(&ln[7], 0);
    }
    if (g_wm_w < 256) g_wm_w = 256;
    if (g_wm_h < 192) g_wm_h = 192;
    if (g_wm_bar_h < 16 || g_wm_bar_h > 32) g_wm_bar_h = 22;
}

static void term_scroll(int t) {
    char *b = &g_term_buf[t * TERM_CELLS];
    int r, c;
    for (r = 0; r < TERM_ROWS - 1; r++) {
        for (c = 0; c < TERM_COLS; c++) b[r * TERM_COLS + c] = b[(r + 1) * TERM_COLS + c];
    }
    for (c = 0; c < TERM_COLS; c++) b[(TERM_ROWS - 1) * TERM_COLS + c] = ' ';
}

static void term_putc_slot(int t, int ch) {
    if (t < 0 || t >= WM_MAX_TERMS) return;
    char *b = &g_term_buf[t * TERM_CELLS];
    if (ch == '\r') return;
    if (ch == '\n') {
        g_term_cx[t] = 0;
        g_term_cy[t]++;
        if (g_term_cy[t] >= TERM_ROWS) { term_scroll(t); g_term_cy[t] = TERM_ROWS - 1; }
        return;
    }
    if (ch == '\t') {
        int sp = 4 - (g_term_cx[t] & 3);
        while (sp-- > 0) term_putc_slot(t, ' ');
        return;
    }
    if (ch >= 32 && ch < 127) {
        b[g_term_cy[t] * TERM_COLS + g_term_cx[t]] = ch;
        g_term_cx[t]++;
        if (g_term_cx[t] >= TERM_COLS) {
            g_term_cx[t] = 0;
            g_term_cy[t]++;
            if (g_term_cy[t] >= TERM_ROWS) { term_scroll(t); g_term_cy[t] = TERM_ROWS - 1; }
        }
    }
}

static void term_puts_slot(int t, const char *s) {
    int i = 0;
    while (s[i]) term_putc_slot(t, s[i++]);
}

void wm_term_putc(int ch) {
    term_putc_slot(g_active_term_slot, ch);
}

static void term_exec_slot(int t, const char *cmd) {
    term_puts_slot(t, "$ ");
    term_puts_slot(t, cmd);
    term_putc_slot(t, '\n');
    g_active_term_slot = t;
    int s_in  = u_dup(STDIN_FILENO);
    int s_out = u_dup(STDOUT_FILENO);
    int s_err = u_dup(STDERR_FILENO);
    int tty   = u_open("/dev/tty", O_RDWR);
    if (tty >= 0) {
        u_dup2(tty, STDIN_FILENO);
        u_dup2(tty, STDOUT_FILENO);
        u_dup2(tty, STDERR_FILENO);
        u_close(tty);
    }
    sh_exec_line(cmd);
    u_dup2(s_in, STDIN_FILENO);
    u_dup2(s_out, STDOUT_FILENO);
    u_dup2(s_err, STDERR_FILENO);
    u_close(s_in);
    u_close(s_out);
    u_close(s_err);
}

static void wm_focus(int wid) {
    if (wid < 0 || wid >= WM_MAX_WINS || !g_win_used[wid]) return;
    int i, pos = -1;
    for (i = 0; i < g_zcount; i++) if (g_zorder[i] == wid) { pos = i; break; }
    if (pos >= 0) {
        for (i = pos; i < g_zcount - 1; i++) g_zorder[i] = g_zorder[i + 1];
        g_zorder[g_zcount - 1] = wid;
    }
    g_focus_win = wid;
}

static void wm_close(int wid) {
    if (wid < 0 || wid >= WM_MAX_WINS || !g_win_used[wid]) return;
    g_term_used[g_win_app[wid]] = 0;
    g_win_used[wid] = 0;
    int i, pos = -1;
    for (i = 0; i < g_zcount; i++) if (g_zorder[i] == wid) { pos = i; break; }
    if (pos >= 0) {
        for (i = pos; i < g_zcount - 1; i++) g_zorder[i] = g_zorder[i + 1];
        g_zcount--;
    }
    g_focus_win = (g_zcount > 0) ? g_zorder[g_zcount - 1] : -1;
}

static int wm_spawn_term(int x, int y, int w, int h) {
    int wid = -1, i;
    for (i = 0; i < WM_MAX_WINS; i++) if (!g_win_used[i]) { wid = i; break; }
    if (wid < 0) return -1;
    int t = -1;
    for (i = 0; i < WM_MAX_TERMS; i++) if (!g_term_used[i]) { t = i; break; }
    if (t < 0) return -1;

    g_term_used[t] = 1;
    g_term_cx[t] = 0; g_term_cy[t] = 0;
    g_term_in_len[t] = 0; g_term_in[t * 48] = 0;
    for (i = 0; i < TERM_CELLS; i++) g_term_buf[t * TERM_CELLS + i] = ' ';

    g_win_used[wid] = 1;
    g_win_app[wid]  = t;
    g_win_x[wid]    = x;
    g_win_y[wid]    = y;
    g_win_w[wid]    = w;
    g_win_h[wid]    = h;
    char *ttl = &g_win_title[wid * 20];
    k_strcpy(ttl, "Term #");
    ttl[6] = '1' + t; ttl[7] = 0;
    g_zorder[g_zcount++] = wid;
    wm_focus(wid);
    return wid;
}

static void wm_draw_term(int wid, int x, int y, int w, int h) {
    int t = g_win_app[wid];
    int bg = drv_rgb(10, 14, 22);
    int fg = drv_rgb(200, 240, 210);
    drv_fb_rect(x + 2, y + 18, w - 4, h - 20, bg);

    int max_r = (h - 36) / 9;
    int max_c = (w - 12) / 8;
    if (max_r > TERM_ROWS) max_r = TERM_ROWS;
    if (max_c > TERM_COLS) max_c = TERM_COLS;
    int start_r = (g_term_cy[t] + 1 > max_r) ? (g_term_cy[t] + 1 - max_r) : 0;

    char *b = &g_term_buf[t * TERM_CELLS];
    int r, c;
    for (r = 0; r < max_r && start_r + r < TERM_ROWS; r++) {
        for (c = 0; c < max_c; c++) {
            int ch = b[(start_r + r) * TERM_COLS + c];
            if (ch > 32 && ch < 127) drv_fb_char(x + 6 + c * 8, y + 22 + r * 9, ch, fg, bg);
        }
    }
    int py = y + h - 14;
    drv_fb_rect(x + 2, py - 2, w - 4, 14, drv_rgb(18, 26, 40));
    drv_fb_text(x + 6, py, ">", drv_rgb(100, 220, 255), drv_rgb(18, 26, 40));
    drv_fb_text(x + 16, py, &g_term_in[t * 48], drv_rgb(255, 255, 255), drv_rgb(18, 26, 40));
    int curx = x + 16 + g_term_in_len[t] * 8;
    if (curx < x + w - 10) drv_fb_rect(curx, py, 6, 8, drv_rgb(100, 240, 170));
}

static void wm_render(void) {
    drv_fb_clear(g_wm_col_bg);

    /* Top Taskbar & Standalone App Launcher */
    drv_fb_rect(0, 0, g_wm_w, g_wm_bar_h, g_wm_col_bar);
    drv_fb_rect(0, g_wm_bar_h - 1, g_wm_w, 1, drv_rgb(64, 96, 148));
    drv_fb_text(6, 7, "MAYNIX", drv_rgb(110, 210, 255), g_wm_col_bar);

    const char *btns[7];
    btns[0] = "+TRM"; btns[1] = "EDT"; btns[2] = "FLS";
    btns[3] = "CLC";  btns[4] = "SYS"; btns[5] = "GMS"; btns[6] = "QUIT";
    int b;
    for (b = 0; b < 7; b++) {
        int bx = 64 + b * 44;
        int bcol = (b == 6) ? drv_rgb(142, 46, 56)
                 : (b == 5) ? drv_rgb(42, 124, 68)
                 : drv_rgb(44, 72, 114);
        drv_fb_rect(bx, 3, 40, 16, bcol);
        drv_fb_text(bx + 4, 7, btns[b], drv_rgb(245, 250, 255), bcol);
    }

    int tx = 376, zi;
    for (zi = 0; zi < g_zcount && tx + 52 < g_wm_w - 60; zi++) {
        int wid = g_zorder[zi];
        int tcol = (wid == g_focus_win) ? g_wm_col_acc : drv_rgb(36, 54, 82);
        drv_fb_rect(tx, 3, 52, 16, tcol);
        drv_fb_text(tx + 3, 7, &g_win_title[wid * 20], drv_rgb(245, 250, 255), tcol);
        tx += 55;
    }

    gui_draw_num(g_wm_w - 60, 7, g_wm_w, drv_rgb(160, 190, 225), g_wm_col_bar);
    drv_fb_char(g_wm_w - 36, 7, 'x', drv_rgb(130, 160, 195), g_wm_col_bar);
    gui_draw_num(g_wm_w - 28, 7, g_wm_h, drv_rgb(160, 190, 225), g_wm_col_bar);

    /* Desktop hint */
    drv_fb_text(14, g_wm_h - 18, "Standalone /bin apps: EDT(edit) FLS(files) CLC(calc) SYS(sysmon) GMS(5 games)",
                drv_rgb(120, 150, 190), g_wm_col_bg);

    for (zi = 0; zi < g_zcount; zi++) {
        int wid = g_zorder[zi];
        if (!g_win_used[wid]) continue;
        int x = g_win_x[wid], y = g_win_y[wid], w = g_win_w[wid], h = g_win_h[wid];
        int focused = (wid == g_focus_win);
        int tbar = focused ? g_wm_col_acc : drv_rgb(42, 56, 78);
        int bdr  = focused ? drv_rgb(100, 165, 250) : drv_rgb(56, 72, 98);

        drv_fb_rect(x + 3, y + 3, w, h, drv_rgb(8, 12, 20));
        drv_fb_rect(x, y, w, h, drv_rgb(22, 30, 46));
        drv_fb_rect(x + 1, y + 1, w - 2, 17, tbar);
        drv_fb_text(x + 6, y + 5, &g_win_title[wid * 20], drv_rgb(250, 252, 255), tbar);
        drv_fb_rect(x + w - 16, y + 3, 13, 13, drv_rgb(172, 52, 62));
        drv_fb_char(x + w - 13, y + 6, 'X', drv_rgb(255, 255, 255), drv_rgb(172, 52, 62));
        drv_fb_box(x, y, w, h, bdr);

        wm_draw_term(wid, x, y, w, h);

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

static int wm_hit_test(int mx, int my) {
    int zi;
    for (zi = g_zcount - 1; zi >= 0; zi--) {
        int wid = g_zorder[zi];
        if (!g_win_used[wid]) continue;
        if (mx >= g_win_x[wid] && mx < g_win_x[wid] + g_win_w[wid] &&
            my >= g_win_y[wid] && my < g_win_y[wid] + g_win_h[wid]) return wid;
    }
    return -1;
}

static void wm_stop_bg(void) {
    if (g_wm_bank >= 0) { u_bank_free(g_wm_bank); g_wm_bank = -1; }
    g_wm_bg_running = 0;
}

int wm_is_running(void) {
    return g_wm_bg_running;
}

/* Process a single PS/2 event; returns 1 if WM should exit, 0 otherwise */
static int wm_handle_event(int ev) {
    int et = (ev >> 24) & 255;
    if (et == 6) return 1;

    if (et == 1) { /* EV_KEY_DOWN */
        int key = ev & 0xFFFF;
        if (key == 27) return 1;
        if (g_focus_win >= 0) {
            int t = g_win_app[g_focus_win];
            if (key == 10 || key == 13) {
                g_term_in[t * 48 + g_term_in_len[t]] = 0;
                if (g_term_in_len[t] > 0) term_exec_slot(t, &g_term_in[t * 48]);
                g_term_in_len[t] = 0; g_term_in[t * 48] = 0;
            } else if ((key == 8 || key == 127) && g_term_in_len[t] > 0) {
                g_term_in_len[t]--; g_term_in[t * 48 + g_term_in_len[t]] = 0;
            } else if (key >= 32 && key < 127 && g_term_in_len[t] < 46) {
                g_term_in[t * 48 + g_term_in_len[t]++] = key;
                g_term_in[t * 48 + g_term_in_len[t]] = 0;
            }
        }
        wm_render();
    } else if (et == 3) { /* EV_MOUSE_DOWN */
        int mx = ev & 4095;
        int my = (ev >> 12) & 4095;
        if (g_games_menu) {
            int gx = 64 + 5 * 44, gy = g_wm_bar_h + 2;
            g_games_menu = 0;
            if (mx >= gx && mx < gx + 116 && my >= gy && my < gy + 104) {
                int gi = (my - gy) / 20;
                if (gi == 0) sh_exec_line("/bin/flappy");
                else if (gi == 1) sh_exec_line("/bin/snake");
                else if (gi == 2) sh_exec_line("/bin/mines");
                else if (gi == 3) sh_exec_line("/bin/solitaire");
                else if (gi == 4) sh_exec_line("/bin/spider");
                wm_render();
                return 0;
            }
        }
        if (my < g_wm_bar_h) {
            if (mx >= 64 && mx < 64 + 7 * 44) {
                int b = (mx - 64) / 44;
                int ox = 40 + (g_wm_cascade & 7) * 24;
                int oy = g_wm_bar_h + 20 + (g_wm_cascade & 7) * 18;
                g_wm_cascade++;
                if (b == 0) wm_spawn_term(ox, oy, 400, 240);
                else if (b == 1) sh_exec_line("/bin/edit /etc/wm.conf");
                else if (b == 2) sh_exec_line("/bin/files /");
                else if (b == 3) sh_exec_line("/bin/calc");
                else if (b == 4) sh_exec_line("/bin/sysmon");
                else if (b == 5) g_games_menu = 1;
                else if (b == 6) return 1;
            } else if (mx >= 376) {
                int ti = (mx - 376) / 55;
                if (ti >= 0 && ti < g_zcount) wm_focus(g_zorder[ti]);
            }
        } else {
            int wid = wm_hit_test(mx, my);
            if (wid >= 0) {
                wm_focus(wid);
                int x = g_win_x[wid], y = g_win_y[wid], w = g_win_w[wid], h = g_win_h[wid];
                if (my < y + 18 && mx >= x + w - 18) {
                    wm_close(wid);
                } else if (my < y + 18) {
                    g_drag_win = wid; g_drag_ox = mx - x; g_drag_oy = my - y;
                } else if (mx >= x + w - 14 && my >= y + h - 14) {
                    g_resize_win = wid; g_resize_mx = mx; g_resize_my = my;
                    g_resize_ow = w; g_resize_oh = h;
                }
            }
        }
        wm_render();
    } else if (et == 4) {
        g_drag_win = -1; g_resize_win = -1;
    } else if (et == 5) {
        int mx = ev & 4095, my = (ev >> 12) & 4095;
        if (g_drag_win >= 0) {
            int nx = mx - g_drag_ox, ny = my - g_drag_oy;
            if (ny < g_wm_bar_h) ny = g_wm_bar_h;
            if (nx < 0) nx = 0;
            g_win_x[g_drag_win] = nx; g_win_y[g_drag_win] = ny;
            wm_render();
        } else if (g_resize_win >= 0) {
            int nw = g_resize_ow + (mx - g_resize_mx);
            int nh = g_resize_oh + (my - g_resize_my);
            if (nw < 160) nw = 160;
            if (nh < 100) nh = 100;
            if (g_win_x[g_resize_win] + nw > g_wm_w) nw = g_wm_w - g_win_x[g_resize_win];
            if (g_win_y[g_resize_win] + nh > g_wm_h) nh = g_wm_h - g_win_y[g_resize_win];
            g_win_w[g_resize_win] = nw; g_win_h[g_resize_win] = nh;
            wm_render();
        }
    }
    return 0;
}

static int wm_init_desktop(void) {
    if (g_wm_bank < 0) {
        g_wm_bank = u_bank_alloc();
        if (g_wm_bank < 0) return -1;
    }
    int wm_base = u_bank_map(1, g_wm_bank);
    g_term_buf  = (char *)wm_base;
    g_wm_io_tmp = (char *)(wm_base + WM_MAX_TERMS * TERM_CELLS);

    wm_load_config();
    drv_fb_set_mode(g_wm_w, g_wm_h);
    g_wm_w = drv_fb_width();
    g_wm_h = drv_fb_height();

    int i;
    for (i = 0; i < WM_MAX_WINS; i++) g_win_used[i] = 0;
    for (i = 0; i < WM_MAX_TERMS; i++) g_term_used[i] = 0;
    g_zcount = 0; g_focus_win = -1; g_drag_win = -1; g_resize_win = -1;
    g_games_menu = 0; g_wm_cascade = 0;

    int w_term = wm_spawn_term(24, g_wm_bar_h + 18, 420, 260);
    if (w_term >= 0) {
        int t = g_win_app[w_term];
        term_exec_slot(t, "uname");
        term_exec_slot(t, "lshw");
        wm_focus(w_term);
    }
    wm_render();
    return 0;
}

int wm_start_bg(void) {
    if (g_wm_bg_running) return 0;
    if (wm_init_desktop() < 0) return 1;
    g_wm_bg_running = 1;
    u_puts("[wm running on core 0 alongside UART console]\n");
    return 0;
}

void wm_poll(void) {
    if (!g_wm_bg_running) return;
    while (drv_ps2_count() > 0) {
        if (wm_handle_event(drv_ps2_pop())) {
            wm_stop_bg();
            return;
        }
    }
}

int cmd_wm(int interactive) {
    if (wm_init_desktop() < 0) return 1;
    if (!interactive) {
        u_printf("wm: %dx%d desktop (standalone /bin apps + 5 games)\n", g_wm_w, g_wm_h);
        wm_stop_bg();
        return 0;
    }
    g_wm_bg_running = 1;
    while (g_wm_bg_running) {
        if (wm_handle_event(drv_ps2_wait())) break;
    }
    wm_stop_bg();
    return 0;
}
