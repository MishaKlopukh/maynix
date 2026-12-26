#ifndef MAYNIX_LIBC_WM_H
#define MAYNIX_LIBC_WM_H

/* ============================================================================
 * MAYNIX Window Manager Client Library (`include/libc/wm.h`)
 *   Allows any standalone MEX2 graphical application to create real framed,
 *   draggable, resizable WM windows and draw in window-relative coordinates
 *   via SYS_WM (39) + SYS_GFX (32)!
 * ============================================================================ */

#include "gfx.h"

/* Window Manager Client Events (returned by wm_wait_event / wm_poll_event) */
#define WM_EV_NONE       0
#define WM_EV_KEY        1 /* key = ev & 0xFFFF */
#define WM_EV_MOUSE_DOWN 3 /* client-rel mx = ev & 4095, my = (ev >> 12) & 4095 */
#define WM_EV_MOUSE_UP   4
#define WM_EV_MOUSE_MOVE 5
#define WM_EV_CLOSE      6 /* [X] clicked, ESC on chrome, or SDL quit */
#define WM_EV_RCLICK     7
#define WM_EV_REDRAW     8 /* window was moved or resized -> app should redraw */

/* SYS_WM opcodes */
#define WM_OP_CREATE     0 /* a1=title_ptr, a2=(w<<16)|h -> wid */
#define WM_OP_DESTROY    1 /* a1=wid */
#define WM_OP_GET_POS    2 /* a1=wid -> (cx<<16)|cy */
#define WM_OP_GET_SIZE   3 /* a1=wid -> (cw<<16)|ch */
#define WM_OP_BEGIN_DRAW 4 /* a1=wid -> composites desktop + window chrome */
#define WM_OP_END_DRAW   5 /* a1=wid -> draws resize grip & presents */
#define WM_OP_WAIT_EV      6 /* a1=wid -> blocks until app-relevant event */
#define WM_OP_POLL_EV      7 /* a1=wid -> non-blocking poll */
#define WM_OP_PANEL_RESET  8 /* a1=title_ptr (0 to clear) */
#define WM_OP_PANEL_ADD    9 /* a1=label_ptr, a2=cmd_ptr */
#define WM_OP_SPAWN       10 /* a1=cmd_ptr -> spawn cooperative GUI task */

static int g_wmc_x;
static int g_wmc_y;
static int g_wmc_w;
static int g_wmc_h;

static int wm_create(const char *title, int w, int h) {
    return wm_sys(WM_OP_CREATE, (int)title, ((w & 0xFFFF) << 16) | (h & 0xFFFF));
}

static void wm_destroy(int wid) {
    wm_sys(WM_OP_DESTROY, wid, 0);
}

static void wm_refresh_geom(int wid) {
    int p = wm_sys(WM_OP_GET_POS, wid, 0);
    int s = wm_sys(WM_OP_GET_SIZE, wid, 0);
    g_wmc_x = (p >> 16) & 0xFFFF;
    g_wmc_y = p & 0xFFFF;
    g_wmc_w = (s >> 16) & 0xFFFF;
    g_wmc_h = s & 0xFFFF;
}

static int wm_width(void)  { return g_wmc_w; }
static int wm_height(void) { return g_wmc_h; }

static void wm_begin_draw(int wid) {
    wm_sys(WM_OP_BEGIN_DRAW, wid, 0);
    wm_refresh_geom(wid);
}

static void wm_end_draw(int wid) {
    wm_sys(WM_OP_END_DRAW, wid, 0);
}

static int wm_wait_event(int wid) { return wm_sys(WM_OP_WAIT_EV, wid, 0); }
static int wm_poll_event(int wid) { return wm_sys(WM_OP_POLL_EV, wid, 0); }

static void wm_panel_reset(const char *title) {
    wm_sys(WM_OP_PANEL_RESET, (int)title, 0);
}

static void wm_panel_add(const char *label, const char *cmd) {
    wm_sys(WM_OP_PANEL_ADD, (int)label, (int)cmd);
}

static int wm_spawn(const char *cmd) {
    return wm_sys(WM_OP_SPAWN, (int)cmd, 0);
}

/* Window-relative clipped drawing primitives */
static void wm_clear(int col) {
    gfx_rect(g_wmc_x, g_wmc_y, g_wmc_w, g_wmc_h, col);
}

static void wm_rect(int x, int y, int w, int h, int col) {
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > g_wmc_w) w = g_wmc_w - x;
    if (y + h > g_wmc_h) h = g_wmc_h - y;
    if (w > 0 && h > 0) gfx_rect(g_wmc_x + x, g_wmc_y + y, w, h, col);
}

static void wm_box(int x, int y, int w, int h, int col) {
    wm_rect(x, y, w, 1, col);
    wm_rect(x, y + h - 1, w, 1, col);
    wm_rect(x, y, 1, h, col);
    wm_rect(x + w - 1, y, 1, h, col);
}

static void wm_text(int x, int y, const char *s, int fg, int bg) {
    if (x < 0 || y < 0 || y + 8 > g_wmc_h || x >= g_wmc_w) return;
    int i = 0;
    while (s[i] && x + i * 8 + 8 <= g_wmc_w) {
        gfx_char(g_wmc_x + x + i * 8, g_wmc_y + y, s[i], fg, bg);
        i++;
    }
}

static void wm_char(int x, int y, int ch, int fg, int bg) {
    if (x < 0 || y < 0 || x + 8 > g_wmc_w || y + 8 > g_wmc_h) return;
    gfx_char(g_wmc_x + x, g_wmc_y + y, ch, fg, bg);
}

static void wm_int(int x, int y, int v, int fg, int bg) {
    char buf[16];
    int p = 0;
    if (v < 0) { buf[p++] = '-'; v = -v; }
    if (v == 0) { buf[p++] = '0'; }
    else {
        char tmp[14];
        int n = 0;
        while (v > 0 && n < 13) { tmp[n++] = '0' + smod(v, 10); v = sdiv(v, 10); }
        while (n > 0) buf[p++] = tmp[--n];
    }
    buf[p] = 0;
    wm_text(x, y, buf, fg, bg);
}

#endif
