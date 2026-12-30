#ifndef MAYNIX_GFX_H
#define MAYNIX_GFX_H

#include "../maynix/mexe_sys.h"

/* ============================================================================
 * MAYNIX Standalone Userspace Graphics & Input Library (include/libc/gfx.h)
 *   Backed by kernel SYS_GFX (syscall #32) — zero LRAM footprint in kernel!
 *   Matches MAYN PS/2 & SDL2 event encoding:
 *     et = (ev >> 24) & 255:
 *       1 = EV_KEY_DOWN (key = ev & 0xFFFF; UP=0x100, DN=0x101, LT=0x102, RT=0x103)
 *       3 = EV_MOUSE_DOWN (left click;  mx = ev & 4095, my = (ev >> 12) & 4095)
 *       4 = EV_MOUSE_UP
 *       5 = EV_MOUSE_MOVE
 *       6 = EV_QUIT
 *       7 = EV_MOUSE_RCLICK (right click; mx = ev & 4095, my = (ev >> 12) & 4095)
 * ============================================================================ */

#define KEY_UP     0x100
#define KEY_DOWN   0x101
#define KEY_LEFT   0x102
#define KEY_RIGHT  0x103
#define KEY_HOME   0x104
#define KEY_END    0x105
#define KEY_DELETE 0x106
#define KEY_PGUP   0x107
#define KEY_PGDN   0x108
#define KEY_ESC    27

#define EV_KEY_DOWN     1
#define EV_KEY_UP       2
#define EV_MOUSE_DOWN   3
#define EV_MOUSE_UP     4
#define EV_MOUSE_MOVE   5
#define EV_QUIT         6
#define EV_MOUSE_RCLICK 7

static int rgb(int r, int g, int b) {
    return ((r & 255) << 16) | ((g & 255) << 8) | (b & 255);
}

static void gfx_clear(int col)         { gfx_sys(0, col, 0); }
static void gfx_present(void)          { gfx_sys(1, 0, 0); }
static int  gfx_width(void)            { return gfx_sys(2, 0, 0); }
static int  gfx_height(void)           { return gfx_sys(3, 0, 0); }
static void gfx_set_mode(int w, int h) { gfx_sys(4, w, h); }

static void gfx_rect(int x, int y, int w, int h, int col) {
    if (w <= 0 || h <= 0) return;
    gfx_sys(5, x, y);
    gfx_sys(6, ((w & 0xFFFF) << 16) | (h & 0xFFFF), col);
}

static void gfx_box(int x, int y, int w, int h, int col) {
    if (w <= 0 || h <= 0) return;
    gfx_sys(5, x, y);
    gfx_sys(7, ((w & 0xFFFF) << 16) | (h & 0xFFFF), col);
}

static void gfx_text(int x, int y, const char *s, int fg, int bg) {
    gfx_sys(5, x, y);
    gfx_sys(9, bg, 0);
    gfx_sys(8, (int)s, fg);
}

static void gfx_char(int x, int y, int ch, int fg, int bg) {
    gfx_sys(5, x, y);
    gfx_sys(9, bg, 0);
    gfx_sys(10, ch, fg);
}

static void gfx_int(int x, int y, int v, int fg, int bg) {
    char buf[16];
    int p = 0;
    if (v < 0) { buf[p++] = '-'; v = -v; }
    if (v == 0) {
        buf[p++] = '0';
    } else {
        char tmp[14];
        int n = 0;
        while (v > 0 && n < 13) { tmp[n++] = '0' + smod(v, 10); v = sdiv(v, 10); }
        while (n > 0) buf[p++] = tmp[--n];
    }
    buf[p] = 0;
    gfx_text(x, y, buf, fg, bg);
}

static int ps2_count(void) { return gfx_sys(11, 0, 0); }
static int ps2_pop(void)   { return gfx_sys(12, 0, 0); }
static int ps2_wait(void)  { return gfx_sys(13, 0, 0); }

static int ev_type(int ev) { return (ev >> 24) & 255; }
static int ev_key(int ev)  { return ev & 0xFFFF; }
static int ev_mx(int ev)   { return ev & 4095; }
static int ev_my(int ev)   { return (ev >> 12) & 4095; }

static int g_rng_state;
static void rng_seed(int s) { g_rng_state = (s == 0) ? 1234567 : s; }
static int rng_next(void) {
    g_rng_state = (g_rng_state * 1103515245 + 12345) & 0x7FFFFFFF;
    return (g_rng_state >> 8) & 0x7FFF;
}
static int rng_mod(int n) {
    if (n <= 1) return 0;
    int r = rng_next();
    return smod(r, n);
}

static void delay_cyc(int cyc) {
    int t0 = ticks();
    while ((ticks() - t0) < cyc) {}
}

#endif
