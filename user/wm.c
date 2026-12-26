/* ============================================================================
 * MAYNIX Pure Graphical Window Manager Server (`user/wm.c`)
 *
 *   Zero embedded apps! Every GUI app — including `/bin/term` (Terminal),
 *   `/bin/edit`, `/bin/files`, `/bin/calc`, `/bin/sysmon`, and all 5 games —
 *   is a standalone on-disk MEX2 binary that talks to the WM via `<libc/wm.h>`
 *   (`SYS_WM = 39`):
 *     - Window creation/destruction (`wm_create`, `wm_destroy`)
 *     - Desktop & taskbar compositing + window chrome (`wm_begin_draw`, `wm_end_draw`)
 *     - Transparent titlebar dragging, corner resizing, [X] close, and
 *       client-relative event translation (`wm_wait_event`, `wm_poll_event`)
 * ============================================================================ */

#include "wm.h"
#include "coreutils.h"
#include "sh.h"
#include "../include/maynix/hw.h"
#include "../include/libc/stdio.h"
#include "../include/libc/unistd.h"
#include "../include/libc/stdlib.h"
#include "../include/libc/string.h"
#include "../drivers/fb.h"

#define WM_MAX_WINS  8
#define TITLE_H      18

static int  g_wm_inited;
static int  g_wm_bg_running;
static int  g_wm_w;
static int  g_wm_h;
static int  g_wm_bar_h;
static int  g_wm_col_bg;
static int  g_wm_col_bar;
static int  g_wm_col_acc;
static int  g_games_menu;
static int  g_wm_cascade;

/* Window Table (managed solely by the WM server) */
static int  g_win_used[WM_MAX_WINS];
static int  g_win_x[WM_MAX_WINS];
static int  g_win_y[WM_MAX_WINS];
static int  g_win_w[WM_MAX_WINS];
static int  g_win_h[WM_MAX_WINS];
static char g_win_title[WM_MAX_WINS * 20];
static int  g_drag_win;
static int  g_drag_ox;
static int  g_drag_oy;
static int  g_resize_win;
static int  g_resize_mx;
static int  g_resize_my;
static int  g_resize_ow;
static int  g_resize_oh;

void wm_term_putc(int ch) {
    /* Fallback if /dev/tty is written when no standalone term is active */
    putc(ch);
}

static void wm_load_config(void) {
    g_wm_w       = 640;
    g_wm_h       = 480;
    g_wm_bar_h   = 22;
    g_wm_col_bg  = drv_rgb(16, 24, 40);
    g_wm_col_bar = drv_rgb(27, 42, 68);
    g_wm_col_acc = drv_rgb(56, 116, 203);

    char tmp[256];
    int n = u_read_file("/etc/wm.conf", tmp, 256);
    if (n <= 0) return;
    int i = 0;
    while (i < n) {
        char ln[48]; int k = 0;
        while (i < n && tmp[i] != '\n' && k < 47) ln[k++] = tmp[i++];
        if (i < n && tmp[i] == '\n') i++;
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

static void wm_ensure_init(void) {
    if (g_wm_inited) return;
    wm_load_config();
    drv_fb_set_mode(g_wm_w, g_wm_h);
    g_wm_w = drv_fb_width();
    g_wm_h = drv_fb_height();
    int i;
    for (i = 0; i < WM_MAX_WINS; i++) g_win_used[i] = 0;
    g_drag_win = -1;
    g_resize_win = -1;
    g_games_menu = 0;
    g_wm_cascade = 0;
    g_wm_inited = 1;
}

static void wm_draw_desktop_bg(int active_wid) {
    drv_fb_clear(g_wm_col_bg);

    /* Top Taskbar & Standalone App Launcher */
    drv_fb_rect(0, 0, g_wm_w, g_wm_bar_h, g_wm_col_bar);
    drv_fb_rect(0, g_wm_bar_h - 1, g_wm_w, 1, drv_rgb(64, 96, 148));
    drv_fb_text(6, 7, "MAYNIX", drv_rgb(110, 210, 255), g_wm_col_bar);

    const char *btns[7];
    btns[0] = "TERM"; btns[1] = "EDIT"; btns[2] = "FILE";
    btns[3] = "CALC"; btns[4] = "SYS";  btns[5] = "GMS"; btns[6] = "QUIT";
    int b;
    for (b = 0; b < 7; b++) {
        int bx = 64 + b * 44;
        int bcol = (b == 6) ? drv_rgb(142, 46, 56)
                 : (b == 5) ? drv_rgb(42, 124, 68)
                 : drv_rgb(44, 72, 114);
        drv_fb_rect(bx, 3, 40, 16, bcol);
        drv_fb_text(bx + 4, 7, btns[b], drv_rgb(245, 250, 255), bcol);
    }

    /* Active window tab */
    if (active_wid >= 0 && active_wid < WM_MAX_WINS && g_win_used[active_wid]) {
        drv_fb_rect(376, 3, 96, 16, g_wm_col_acc);
        drv_fb_text(380, 7, &g_win_title[active_wid * 20], drv_rgb(245, 250, 255), g_wm_col_acc);
    }

    gui_draw_num(g_wm_w - 60, 7, g_wm_w, drv_rgb(160, 190, 225), g_wm_col_bar);
    drv_fb_char(g_wm_w - 36, 7, 'x', drv_rgb(130, 160, 195), g_wm_col_bar);
    gui_draw_num(g_wm_w - 28, 7, g_wm_h, drv_rgb(160, 190, 225), g_wm_col_bar);

    drv_fb_text(14, g_wm_h - 18, "MAYNIX WM Server — All apps (/bin/term, edit, files, calc, sysmon, games) use <libc/wm.h>",
                drv_rgb(112, 144, 184), g_wm_col_bg);

    if (g_games_menu) {
        int gx = 64 + 5 * 44, gy = g_wm_bar_h + 2;
        int gbg = drv_rgb(24, 42, 64);
        drv_fb_rect(gx, gy, 116, 104, gbg);
        drv_fb_box(gx, gy, 116, 104, drv_rgb(90, 210, 120));
        drv_fb_text(gx + 8, gy + 7,  "Flappy Bird", drv_rgb(255, 224, 96), gbg);
        drv_fb_text(gx + 8, gy + 27, "Snake",       drv_rgb(110, 245, 130), gbg);
        drv_fb_text(gx + 8, gy + 47, "Minesweeper", drv_rgb(255, 140, 140), gbg);
        drv_fb_text(gx + 8, gy + 67, "Solitaire",   drv_rgb(140, 210, 255), gbg);
        drv_fb_text(gx + 8, gy + 87, "Spider 4-S",  drv_rgb(235, 175, 255), gbg);
    }
}

static void wm_draw_chrome(int wid) {
    int x = g_win_x[wid], y = g_win_y[wid], w = g_win_w[wid], h = g_win_h[wid];
    drv_fb_rect(x + 3, y + 3, w, h, drv_rgb(8, 12, 20));
    drv_fb_rect(x, y, w, h, drv_rgb(20, 28, 44));
    drv_fb_rect(x + 1, y + 1, w - 2, TITLE_H - 1, g_wm_col_acc);
    drv_fb_text(x + 6, y + 5, &g_win_title[wid * 20], drv_rgb(250, 252, 255), g_wm_col_acc);
    drv_fb_rect(x + w - 16, y + 3, 13, 13, drv_rgb(172, 52, 62));
    drv_fb_char(x + w - 13, y + 6, 'X', drv_rgb(255, 255, 255), drv_rgb(172, 52, 62));
    drv_fb_box(x, y, w, h, drv_rgb(100, 165, 250));
}

static void wm_draw_grip(int wid) {
    int x = g_win_x[wid], y = g_win_y[wid], w = g_win_w[wid], h = g_win_h[wid];
    int gx = x + w - 10, gy = y + h - 10;
    int gc = drv_rgb(125, 185, 255);
    drv_fb_rect(gx + 6, gy + 2, 2, 6, gc);
    drv_fb_rect(gx + 2, gy + 6, 6, 2, gc);
    drv_fb_rect(gx + 3, gy + 3, 2, 2, gc);
}

/* Filter raw PS/2 event for a client window: handles drag/resize/[X] transparently! */
static int wm_filter_client_event(int wid, int ev) {
    int et = (ev >> 24) & 255;
    if (et == 6) return (6 << 24); /* WM_EV_CLOSE */
    if (et == 1) return ev;        /* WM_EV_KEY */

    int x = g_win_x[wid], y = g_win_y[wid], w = g_win_w[wid], h = g_win_h[wid];
    int cx = x + 2, cy = y + TITLE_H, cw = w - 4, ch = h - TITLE_H - 2;

    if (et == 3 || et == 7) { /* MOUSE_DOWN / RCLICK */
        int mx = ev & 4095, my = (ev >> 12) & 4095;
        if (et == 3 && my < g_wm_bar_h && mx >= 64 + 6 * 44 && mx < 64 + 7 * 44) {
            return (6 << 24); /* QUIT clicked on taskbar */
        }
        if (et == 3 && mx >= x && mx < x + w && my >= y && my < y + TITLE_H) {
            if (mx >= x + w - 18) return (6 << 24); /* [X] close clicked */
            g_drag_win = wid; g_drag_ox = mx - x; g_drag_oy = my - y;
            return 0;
        }
        if (et == 3 && mx >= x + w - 14 && mx < x + w && my >= y + h - 14 && my < y + h) {
            g_resize_win = wid; g_resize_mx = mx; g_resize_my = my;
            g_resize_ow = w; g_resize_oh = h;
            return 0;
        }
        if (mx >= cx && mx < cx + cw && my >= cy && my < cy + ch) {
            int rmx = mx - cx, rmy = my - cy;
            return (et << 24) | ((rmy & 4095) << 12) | (rmx & 4095);
        }
        return 0;
    }
    if (et == 4) {
        g_drag_win = -1; g_resize_win = -1;
        return 0;
    }
    if (et == 5) {
        int mx = ev & 4095, my = (ev >> 12) & 4095;
        if (g_drag_win == wid) {
            int nx = mx - g_drag_ox, ny = my - g_drag_oy;
            if (ny < g_wm_bar_h) ny = g_wm_bar_h;
            if (nx < 0) nx = 0;
            if (nx + w > g_wm_w) nx = g_wm_w - w;
            if (ny + h > g_wm_h) ny = g_wm_h - h;
            g_win_x[wid] = nx; g_win_y[wid] = ny;
            return (8 << 24); /* WM_EV_REDRAW */
        }
        if (g_resize_win == wid) {
            int nw = g_resize_ow + (mx - g_resize_mx);
            int nh = g_resize_oh + (my - g_resize_my);
            if (nw < 180) nw = 180;
            if (nh < 120) nh = 120;
            if (x + nw > g_wm_w) nw = g_wm_w - x;
            if (y + nh > g_wm_h) nh = g_wm_h - y;
            g_win_w[wid] = nw; g_win_h[wid] = nh;
            return (8 << 24); /* WM_EV_REDRAW */
        }
        if (mx >= cx && mx < cx + cw && my >= cy && my < cy + ch) {
            int rmx = mx - cx, rmy = my - cy;
            return (5 << 24) | ((rmy & 4095) << 12) | (rmx & 4095);
        }
        return 0;
    }
    return 0;
}

/* Kernel SYS_WM (39) server dispatcher for standalone <libc/wm.h> apps */
int wm_server_call(int op, int a1, int a2) {
    wm_ensure_init();
    if (op == 0) { /* WM_OP_CREATE */
        int wid = -1, i;
        for (i = 0; i < WM_MAX_WINS; i++) if (!g_win_used[i]) { wid = i; break; }
        if (wid < 0) return -1;
        int req_w = (a2 >> 16) & 0xFFFF;
        int req_h = a2 & 0xFFFF;
        if (req_w < 180) req_w = 180;
        if (req_h < 120) req_h = 120;
        if (req_w > g_wm_w - 16) req_w = g_wm_w - 16;
        if (req_h > g_wm_h - g_wm_bar_h - 24) req_h = g_wm_h - g_wm_bar_h - 24;
        g_win_used[wid] = 1;
        g_win_w[wid] = req_w;
        g_win_h[wid] = req_h;
        g_win_x[wid] = (g_wm_w - req_w) / 2;
        g_win_y[wid] = g_wm_bar_h + ((g_wm_h - g_wm_bar_h - req_h) / 2);
        k_strncpy(&g_win_title[wid * 20], a1 ? (const char *)a1 : "App", 20);
        g_drag_win = -1; g_resize_win = -1;
        return wid;
    }
    if (op == 1) { /* WM_OP_DESTROY */
        if (a1 >= 0 && a1 < WM_MAX_WINS) g_win_used[a1] = 0;
        g_drag_win = -1; g_resize_win = -1;
        wm_draw_desktop_bg(-1);
        drv_fb_present();
        return 0;
    }
    if (a1 < 0 || a1 >= WM_MAX_WINS || !g_win_used[a1]) return -1;
    if (op == 2) { /* WM_OP_GET_POS */
        int cx = g_win_x[a1] + 2, cy = g_win_y[a1] + TITLE_H;
        return ((cx & 0xFFFF) << 16) | (cy & 0xFFFF);
    }
    if (op == 3) { /* WM_OP_GET_SIZE */
        int cw = g_win_w[a1] - 4, ch = g_win_h[a1] - TITLE_H - 2;
        return ((cw & 0xFFFF) << 16) | (ch & 0xFFFF);
    }
    if (op == 4) { /* WM_OP_BEGIN_DRAW */
        wm_draw_desktop_bg(a1);
        wm_draw_chrome(a1);
        return 0;
    }
    if (op == 5) { /* WM_OP_END_DRAW */
        wm_draw_grip(a1);
        drv_fb_present();
        return 0;
    }
    if (op == 6) { /* WM_OP_WAIT_EV */
        while (1) {
            int out = wm_filter_client_event(a1, drv_ps2_wait());
            if (out != 0) return out;
        }
    }
    if (op == 7) { /* WM_OP_POLL_EV */
        while (drv_ps2_count() > 0) {
            int out = wm_filter_client_event(a1, drv_ps2_pop());
            if (out != 0) return out;
        }
        return 0;
    }
    return -1;
}

static int wm_handle_desktop_event(int ev) {
    int et = (ev >> 24) & 255;
    if (et == 6) return 1;
    if (et == 1) {
        int key = ev & 0xFFFF;
        if (key == 27) return 1;
        return 0;
    }
    if (et == 3) {
        int mx = ev & 4095, my = (ev >> 12) & 4095;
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
                wm_draw_desktop_bg(-1);
                drv_fb_present();
                return 0;
            }
        }
        if (my < g_wm_bar_h && mx >= 64 && mx < 64 + 7 * 44) {
            int b = (mx - 64) / 44;
            if (b == 0) sh_exec_line("/bin/term");
            else if (b == 1) sh_exec_line("/bin/edit /etc/wm.conf");
            else if (b == 2) sh_exec_line("/bin/files /");
            else if (b == 3) sh_exec_line("/bin/calc");
            else if (b == 4) sh_exec_line("/bin/sysmon");
            else if (b == 5) g_games_menu = 1;
            else if (b == 6) return 1;
            wm_draw_desktop_bg(-1);
            drv_fb_present();
        }
    }
    return 0;
}

int wm_is_running(void) { return g_wm_bg_running; }

int wm_start_bg(void) {
    wm_ensure_init();
    wm_draw_desktop_bg(-1);
    drv_fb_present();
    g_wm_bg_running = 1;
    u_puts("[wm server running on core 0 alongside UART console]\n");
    return 0;
}

void wm_poll(void) {
    if (!g_wm_bg_running) return;
    while (drv_ps2_count() > 0) {
        if (wm_handle_desktop_event(drv_ps2_pop())) {
            g_wm_bg_running = 0;
            return;
        }
    }
}

int cmd_wm(int interactive) {
    wm_ensure_init();
    wm_draw_desktop_bg(-1);
    drv_fb_present();
    if (!interactive) {
        u_printf("wm: %dx%d WM server (all apps external via <libc/wm.h>)\n", g_wm_w, g_wm_h);
        return 0;
    }
    g_wm_bg_running = 1;
    while (g_wm_bg_running) {
        if (wm_handle_desktop_event(drv_ps2_wait())) break;
    }
    g_wm_bg_running = 0;
    return 0;
}
