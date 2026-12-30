#ifndef MAYNIX_GFX_H
#define MAYNIX_GFX_H

/* Opt in when the application links libc instead of the standalone ABI. */
#ifdef MAYNIX_GFX_LIBC
#include "unistd.h"
static int gfx_sys(int op, int a, int b) { return syscall(SYS_GFX, op, a, b); }
static int sdiv(int a, int b) { return u_sdiv(a, b); }
static int smod(int a, int b) { return u_smod(a, b); }
static int ticks(void) { return u_ticks(); }
#else
#include "../maynix/mexe_sys.h"
#endif

/* ============================================================================
 * MAYNIX Standalone Userspace Graphics & Input Library (include/libc/gfx.h)
 *   Backed by kernel SYS_GFX (syscall #32) with batched command submission!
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

#define GFX_CMD_CAP     512
#define GFX_CMD_CLEAR   1
#define GFX_CMD_RECT    2
#define GFX_CMD_BOX     3
#define GFX_CMD_CHAR    4
#define GFX_CMD_TEXTN   5
#define GFX_CMD_PRESENT 6

static int *g_gfx_cmd;
static int  g_gfx_cmd_cap;
static int  g_gfx_cmd_len;
static int  g_gfx_cmd_fb[64];

static int *gfx_slot_alloc(int words) {
#ifdef __MAYN64__
    int *mhdr = (int *)0x600000000003D;
#else
    int *mhdr = (int *)0x60003D;
#endif
    if (mhdr[1] != 0x4D484550) return (int *)0;
    int hbase = mhdr[0];
    int hend  = mhdr[2];
    int sp_probe = 0;
    int sp_addr = (int)&sp_probe;
    if (sp_addr >= hbase && sp_addr < hend) hend = sp_addr - 256;
    if (hend - hbase < words + 64) return (int *)0;
    int ptr = hend - words;
    mhdr[2] = ptr;
    return (int *)ptr;
}

static int *gfx_cmd_buf(void) {
    if (g_gfx_cmd) return g_gfx_cmd;
    int *p = gfx_slot_alloc(GFX_CMD_CAP);
    if (p) {
        g_gfx_cmd = p;
        g_gfx_cmd_cap = GFX_CMD_CAP;
    } else {
        g_gfx_cmd = g_gfx_cmd_fb;
        g_gfx_cmd_cap = 64;
    }
    return g_gfx_cmd;
}

static int rgb(int r, int g, int b) {
    return ((r & 255) << 16) | ((g & 255) << 8) | (b & 255);
}

static void gfx_flush(void) {
    if (g_gfx_cmd && g_gfx_cmd_len > 0) {
        gfx_sys(14, (int)g_gfx_cmd, g_gfx_cmd_len);
        g_gfx_cmd_len = 0;
    }
}

static void gfx_ensure(int need) {
    gfx_cmd_buf();
    if (g_gfx_cmd_len + need > g_gfx_cmd_cap) gfx_flush();
}

static int gfx_pack_xy(int x, int y) {
    return ((x & 0xFFFF) << 16) | (y & 0xFFFF);
}

static int gfx_pack_wh(int w, int h) {
    return ((w & 0xFFFF) << 16) | (h & 0xFFFF);
}

static void gfx_clear(int col) {
    gfx_ensure(2);
    int n = g_gfx_cmd_len;
    g_gfx_cmd[n]     = GFX_CMD_CLEAR;
    g_gfx_cmd[n + 1] = col;
    g_gfx_cmd_len    = n + 2;
}

static void gfx_present(void) {
    gfx_ensure(1);
    g_gfx_cmd[g_gfx_cmd_len++] = GFX_CMD_PRESENT;
    gfx_flush();
}

static int gfx_width(void)  { return gfx_sys(2, 0, 0); }
static int gfx_height(void) { return gfx_sys(3, 0, 0); }

static void gfx_set_mode(int w, int h) {
    gfx_flush();
    gfx_sys(4, w, h);
}

static void gfx_rect(int x, int y, int w, int h, int col) {
    if (w <= 0 || h <= 0) return;
    gfx_ensure(4);
    int n = g_gfx_cmd_len;
    g_gfx_cmd[n]     = GFX_CMD_RECT;
    g_gfx_cmd[n + 1] = gfx_pack_xy(x, y);
    g_gfx_cmd[n + 2] = gfx_pack_wh(w, h);
    g_gfx_cmd[n + 3] = col;
    g_gfx_cmd_len    = n + 4;
}

static void gfx_hline(int x, int y, int w, int col) {
    gfx_rect(x, y, w, 1, col);
}

static void gfx_vline(int x, int y, int h, int col) {
    gfx_rect(x, y, 1, h, col);
}

static void gfx_box(int x, int y, int w, int h, int col) {
    if (w <= 0 || h <= 0) return;
    gfx_ensure(4);
    int n = g_gfx_cmd_len;
    g_gfx_cmd[n]     = GFX_CMD_BOX;
    g_gfx_cmd[n + 1] = gfx_pack_xy(x, y);
    g_gfx_cmd[n + 2] = gfx_pack_wh(w, h);
    g_gfx_cmd[n + 3] = col;
    g_gfx_cmd_len    = n + 4;
}

static void gfx_char(int x, int y, int ch, int fg, int bg) {
    gfx_ensure(4);
    int n = g_gfx_cmd_len;
    g_gfx_cmd[n]     = GFX_CMD_CHAR | ((ch & 0xFF) << 8);
    g_gfx_cmd[n + 1] = gfx_pack_xy(x, y);
    g_gfx_cmd[n + 2] = fg;
    g_gfx_cmd[n + 3] = bg;
    g_gfx_cmd_len    = n + 4;
}

static void gfx_text_n(int x, int y, const char *s, int len, int fg, int bg) {
    if (!s || len <= 0) return;
    gfx_cmd_buf();
    int max_ch = (g_gfx_cmd_cap - 4) << 2;
    if (max_ch > 256) max_ch = 256;
    if (max_ch < 4) max_ch = 4;
    int off = 0;
    while (off < len) {
        int chunk = len - off;
        if (chunk > max_ch) chunk = max_ch;
        int npack = (chunk + 3) >> 2;
        gfx_ensure(4 + npack);
        int n = g_gfx_cmd_len;
        g_gfx_cmd[n]     = GFX_CMD_TEXTN | ((chunk & 0xFFF) << 8);
        g_gfx_cmd[n + 1] = gfx_pack_xy(x, y);
        g_gfx_cmd[n + 2] = fg;
        g_gfx_cmd[n + 3] = bg;
        int p;
        int idx = off;
        int rem = chunk;
        for (p = 0; p < npack; p++) {
            int pw = s[idx] & 0xFF;
            if (rem > 1) pw = pw | ((s[idx + 1] & 0xFF) << 8);
            if (rem > 2) pw = pw | ((s[idx + 2] & 0xFF) << 16);
            if (rem > 3) pw = pw | ((s[idx + 3] & 0xFF) << 24);
            g_gfx_cmd[n + 4 + p] = pw;
            idx += 4;
            rem -= 4;
        }
        g_gfx_cmd_len = n + 4 + npack;
        off += chunk;
        x += chunk * 8;
    }
}

static void gfx_text(int x, int y, const char *s, int fg, int bg) {
    if (!s) return;
    int len = 0;
    while (s[len]) len++;
    if (len > 0) gfx_text_n(x, y, s, len, fg, bg);
}

/* Fast syscall-free decimal formatter for |v| < 2,000,000,000 */
static int gfx_fmt_int(int v, char *buf) {
    int p = 0;
    if (v == 0) {
        buf[0] = '0';
        buf[1] = 0;
        return 1;
    }
    if (v < 0) {
        buf[p++] = '-';
        if (v < -1999999999) {
            /* Guard INT_MIN / huge 64-bit negatives via syscall div/mod */
            char tmp[24];
            int n = 0;
            while (v != 0 && n < 23) {
                int q = sdiv(v, 10);
                int r = v - q * 10;
                if (r < 0) r = -r;
                tmp[n++] = '0' + r;
                v = q;
            }
            while (n > 0) buf[p++] = tmp[--n];
            buf[p] = 0;
            return p;
        }
        v = -v;
    }
    if (v >= 2000000000) {
        char tmp[24];
        int n = 0;
        while (v > 0 && n < 23) {
            tmp[n++] = '0' + smod(v, 10);
            v = sdiv(v, 10);
        }
        while (n > 0) buf[p++] = tmp[--n];
        buf[p] = 0;
        return p;
    }
    int started = 0;
    int div = 1000000000;
    while (div > 0) {
        int d = 0;
        while (v >= div) { v -= div; d++; }
        if (d > 0 || started || div == 1) {
            buf[p++] = '0' + d;
            started = 1;
        }
        if (div == 1000000000) div = 100000000;
        else if (div == 100000000) div = 10000000;
        else if (div == 10000000) div = 1000000;
        else if (div == 1000000) div = 100000;
        else if (div == 100000) div = 10000;
        else if (div == 10000) div = 1000;
        else if (div == 1000) div = 100;
        else if (div == 100) div = 10;
        else if (div == 10) div = 1;
        else div = 0;
    }
    buf[p] = 0;
    return p;
}

static void gfx_int(int x, int y, int v, int fg, int bg) {
    char buf[26];
    int len = gfx_fmt_int(v, buf);
    gfx_text_n(x, y, buf, len, fg, bg);
}

static int ps2_count(void) { return gfx_sys(11, 0, 0); }
static int ps2_pop(void)   { return gfx_sys(12, 0, 0); }
static int ps2_wait(void)  {
    gfx_flush();
    return gfx_sys(13, 0, 0);
}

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
    if ((n & (n - 1)) == 0) return r & (n - 1);
    return smod(r, n);
}

static void delay_cyc(int cyc) {
    usleep(cyc);
}

#endif
