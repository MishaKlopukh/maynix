/* ============================================================================
 * MAYNIX Pure Graphical Window Manager Server (`user/wm.c`)
 *
 *   Zero hardcoded apps, zero hardcoded taskbar launchers!
 *   - Configured solely by `/etc/wm.conf` (resolution + visual theme)
 *   - Serves standalone `<libc/wm.h>` client windows via `SYS_WM = 39`:
 *       * Window creation/destruction (`wm_create`, `wm_destroy`)
 *       * Desktop backdrop + window chrome (`wm_begin_draw`, `wm_end_draw`)
 *       * Titlebar dragging, corner resizing, [X] close, and client-relative
 *         event routing (`wm_wait_event`, `wm_poll_event`)
 *   - Interactive desktop shell & launcher lives in `/bin/mde` (`/etc/mde.conf`)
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

#define WM_MAX_WINS   8
#define WM_MAX_PANEL  8
#define TITLE_H       18

static int  g_wm_inited;
static int  g_wm_bg_running;
static int  g_wm_w;
static int  g_wm_h;
static int  g_wm_bar_h;
static int  g_wm_col_bg;
static int  g_wm_col_bar;
static int  g_wm_col_acc;

/* Dynamic desktop panel registered by /bin/mde (zero hardcoded apps!) */
static int  g_panel_count;
static char g_panel_title[16];
static char g_panel_lbl[WM_MAX_PANEL * 16];
static char g_panel_cmd[WM_MAX_PANEL * 48];

/* Window Table & Z-Order Stack (managed solely by the WM server) */
static int  g_win_used[WM_MAX_WINS];
static int  g_win_x[WM_MAX_WINS];
static int  g_win_y[WM_MAX_WINS];
static int  g_win_w[WM_MAX_WINS];
static int  g_win_h[WM_MAX_WINS];
static char g_win_title[WM_MAX_WINS * 20];
static int  g_zorder[WM_MAX_WINS];
static int  g_zcount;
static int  g_wm_cascade;
static int  g_wm_dirty_bg;
static int  g_drag_win;
static int  g_drag_ox;
static int  g_drag_oy;
static int  g_resize_win;
static int  g_resize_mx;
static int  g_resize_my;
static int  g_resize_ow;
static int  g_resize_oh;

void wm_term_putc(int ch) {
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
        if (strncmp(ln, "width=", 6) == 0)        g_wm_w = strtol(&ln[6], 0);
        else if (strncmp(ln, "height=", 7) == 0)  g_wm_h = strtol(&ln[7], 0);
        else if (strncmp(ln, "taskbar=", 8) == 0) g_wm_bar_h = strtol(&ln[8], 0);
        else if (strncmp(ln, "bg=", 3) == 0)      g_wm_col_bg = strtol(&ln[3], 0);
        else if (strncmp(ln, "bar=", 4) == 0)     g_wm_col_bar = strtol(&ln[4], 0);
        else if (strncmp(ln, "accent=", 7) == 0)  g_wm_col_acc = strtol(&ln[7], 0);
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
    g_zcount = 0;
    g_wm_cascade = 0;
    g_wm_dirty_bg = 1;
    g_drag_win = -1;
    g_resize_win = -1;
    g_wm_inited = 1;
}

static void wm_z_remove(int wid) {
    int i, j = 0;
    for (i = 0; i < g_zcount; i++) {
        if (g_zorder[i] != wid) g_zorder[j++] = g_zorder[i];
    }
    g_zcount = j;
}

static void wm_z_push(int wid) {
    wm_z_remove(wid);
    if (g_zcount < WM_MAX_WINS) g_zorder[g_zcount++] = wid;
}

static int wm_panel_start_x(void) {
    int n = strlen(g_panel_title[0] ? g_panel_title : "MAYNIX WM");
    int tx = 12 + n * 8 + 8;
    return (tx < 56) ? 56 : tx;
}

static void wm_draw_topbar(int active_wid) {
    drv_fb_rect(0, 0, g_wm_w, g_wm_bar_h, g_wm_col_bar);
    drv_fb_rect(0, g_wm_bar_h - 1, g_wm_w, 1, drv_rgb(64, 96, 148));
    const char *hdr = g_panel_title[0] ? g_panel_title : "MAYNIX WM";
    drv_fb_text(8, 7, hdr, drv_rgb(110, 210, 255), g_wm_col_bar);

    int bx = wm_panel_start_x();
    int i;
    for (i = 0; i < g_panel_count; i++) {
        int col = drv_rgb(44, 72, 114);
        drv_fb_rect(bx, 3, 44, 16, col);
        drv_fb_text(bx + 4, 7, &g_panel_lbl[i * 16], drv_rgb(245, 250, 255), col);
        bx += 48;
    }

    /* Window tabs for ALL open windows in Z-order */
    int tx = bx + 6;
    for (i = 0; i < g_zcount; i++) {
        int w = g_zorder[i];
        if (!g_win_used[w]) continue;
        if (tx + 68 >= g_wm_w - 68) break;
        int tcol = (w == active_wid) ? g_wm_col_acc : drv_rgb(38, 56, 86);
        drv_fb_rect(tx, 3, 64, 16, tcol);
        char short_t[8];
        strncpy(short_t, &g_win_title[w * 20], 8);
        drv_fb_text(tx + 4, 7, short_t, drv_rgb(245, 250, 255), tcol);
        tx += 68;
    }

    gui_draw_num(g_wm_w - 60, 7, g_wm_w, drv_rgb(160, 190, 225), g_wm_col_bar);
    drv_fb_char(g_wm_w - 36, 7, 'x', drv_rgb(130, 160, 195), g_wm_col_bar);
    gui_draw_num(g_wm_w - 28, 7, g_wm_h, drv_rgb(160, 190, 225), g_wm_col_bar);
}

static void wm_draw_titlebar(int wid, int active) {
    int x = g_win_x[wid], y = g_win_y[wid], w = g_win_w[wid], h = g_win_h[wid];
    int tcol = active ? g_wm_col_acc : drv_rgb(42, 62, 92);
    int bcol = active ? drv_rgb(100, 165, 250) : drv_rgb(64, 88, 124);
    drv_fb_rect(x + 1, y + 1, w - 2, TITLE_H - 1, tcol);
    drv_fb_text(x + 6, y + 5, &g_win_title[wid * 20], drv_rgb(250, 252, 255), tcol);
    drv_fb_rect(x + w - 16, y + 3, 13, 13, drv_rgb(172, 52, 62));
    drv_fb_char(x + w - 13, y + 6, 'X', drv_rgb(255, 255, 255), drv_rgb(172, 52, 62));
    drv_fb_box(x, y, w, h, bcol);
}

static void wm_draw_chrome(int wid, int active) {
    int x = g_win_x[wid], y = g_win_y[wid], w = g_win_w[wid], h = g_win_h[wid];
    drv_fb_rect(x + 3, y + 3, w, h, drv_rgb(8, 12, 20));
    drv_fb_rect(x, y, w, h, drv_rgb(20, 28, 44));
    wm_draw_titlebar(wid, active);
}

static void wm_draw_desktop_bg(int active_wid) {
    drv_fb_clear(g_wm_col_bg);
    int i;
    for (i = 0; i < g_zcount; i++) {
        int w = g_zorder[i];
        if (w != active_wid && g_win_used[w]) {
            wm_draw_chrome(w, 0);
        }
    }
    wm_draw_topbar(active_wid);
}

static void wm_draw_grip(int wid) {
    int x = g_win_x[wid], y = g_win_y[wid], w = g_win_w[wid], h = g_win_h[wid];
    int gx = x + w - 10, gy = y + h - 10;
    int gc = drv_rgb(125, 185, 255);
    drv_fb_rect(gx + 6, gy + 2, 2, 6, gc);
    drv_fb_rect(gx + 2, gy + 6, 6, 2, gc);
    drv_fb_rect(gx + 3, gy + 3, 2, 2, gc);
}

/* Filter raw PS/2 event for a client window: handles drag/resize/[X] transparently */
static int wm_filter_client_event(int wid, int ev) {
    int et = (ev >> 24) & 255;
    if (et == 6) return (6 << 24); /* WM_EV_CLOSE */
    if (et == 1) return ev;        /* WM_EV_KEY */

    int x = g_win_x[wid], y = g_win_y[wid], w = g_win_w[wid], h = g_win_h[wid];
    int cx = x + 2, cy = y + TITLE_H, cw = w - 4, ch = h - TITLE_H - 2;

    if (et == 3 || et == 7) { /* MOUSE_DOWN / RCLICK */
        int mx = ev & 4095, my = (ev >> 12) & 4095;
        if (et == 3 && my < g_wm_bar_h && g_panel_count > 0) {
            int pstart = wm_panel_start_x();
            if (mx >= pstart && mx < pstart + g_panel_count * 48) {
                int bi = (mx - pstart) / 48;
                if (bi >= 0 && bi < g_panel_count) {
                    sh_exec_line(&g_panel_cmd[bi * 48]);
                    return (8 << 24); /* WM_EV_REDRAW */
                }
            }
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
            g_wm_dirty_bg = 1;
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
            g_wm_dirty_bg = 1;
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

        /* Dim previous top window's titlebar while keeping its live pixels intact! */
        if (g_zcount > 0) {
            int prev = g_zorder[g_zcount - 1];
            if (g_win_used[prev]) wm_draw_titlebar(prev, 0);
        }

        int cx = 24 + (g_wm_cascade & 3) * 38;
        int cy = g_wm_bar_h + 14 + (g_wm_cascade & 3) * 26;
        g_wm_cascade++;
        if (cx + req_w > g_wm_w - 8) cx = g_wm_w - req_w - 8;
        if (cy + req_h > g_wm_h - 8) cy = g_wm_h - req_h - 8;
        if (cx < 4) cx = 4;
        if (cy < g_wm_bar_h + 2) cy = g_wm_bar_h + 2;

        g_win_used[wid] = 1;
        g_win_w[wid] = req_w;
        g_win_h[wid] = req_h;
        g_win_x[wid] = cx;
        g_win_y[wid] = cy;
        strncpy(&g_win_title[wid * 20], a1 ? (const char *)a1 : "App", 20);
        wm_z_push(wid);
        /* Only wipe backdrop when first window opens; keep existing windows visible! */
        if (g_zcount == 1) g_wm_dirty_bg = 1;
        else g_wm_dirty_bg = 0;
        g_drag_win = -1; g_resize_win = -1;
        return wid;
    }
    if (op == 1) { /* WM_OP_DESTROY */
        if (a1 >= 0 && a1 < WM_MAX_WINS) g_win_used[a1] = 0;
        wm_z_remove(a1);
        g_drag_win = -1; g_resize_win = -1;
        g_wm_dirty_bg = 1;
        int top = (g_zcount > 0) ? g_zorder[g_zcount - 1] : -1;
        wm_draw_desktop_bg(top);
        drv_fb_present();
        return 0;
    }
    if (op == 8) { /* WM_OP_PANEL_RESET */
        g_panel_count = 0;
        if (a1) strncpy(g_panel_title, (const char *)a1, 16);
        else g_panel_title[0] = 0;
        return 0;
    }
    if (op == 9) { /* WM_OP_PANEL_ADD */
        if (g_panel_count >= WM_MAX_PANEL || !a1 || !a2) return -1;
        strncpy(&g_panel_lbl[g_panel_count * 16], (const char *)a1, 16);
        strncpy(&g_panel_cmd[g_panel_count * 48], (const char *)a2, 48);
        g_panel_count++;
        return g_panel_count;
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
        if (g_wm_dirty_bg) {
            wm_draw_desktop_bg(a1);
            g_wm_dirty_bg = 0;
        } else {
            wm_draw_topbar(a1);
        }
        wm_draw_chrome(a1, 1);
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

int wm_is_running(void) { return g_wm_bg_running; }

int wm_start_bg(void) {
    wm_ensure_init();
    wm_draw_desktop_bg(-1);
    drv_fb_present();
    g_wm_bg_running = 1;
    puts("[wm server running on core 0 alongside UART console]\n");
    return 0;
}

void wm_poll(void) {
    if (!g_wm_bg_running) return;
    while (drv_ps2_count() > 0) {
        int ev = drv_ps2_pop();
        int et = (ev >> 24) & 255;
        if (et == 6 || (et == 1 && (ev & 0xFFFF) == 27)) {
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
        printf("wm: %dx%d pure WM server (run 'mde' for desktop environment)\n", g_wm_w, g_wm_h);
        return 0;
    }
    /* Launch the standalone, config-driven MAYNIX Desktop Environment */
    sh_exec_line("/bin/mde");
    return 0;
}
