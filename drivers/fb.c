#include "fb.h"
#include "../kernel/vmm.h"
#include "../kernel/res.h"

static void fb_ensure_map(void) {
    int tile = res_tile(MAYN_RES_DISPLAY, 0);
    if (tile >= 0 && (g_win_tile[GFX_WIN] != tile || g_win_off[GFX_WIN] != 0))
        vmm_map_win(GFX_WIN, tile, 0);
}

static void ps2_ensure_map(void) {
    int tile = res_tile(MAYN_RES_INPUT, 0);
    if (tile >= 0 && (g_win_tile[GFX_WIN] != tile || g_win_off[GFX_WIN] != 0))
        vmm_map_win(GFX_WIN, tile, 0);
}

static int fb_s16(int v) {
    v = v & 0xFFFF;
    return (v >= 32768) ? (v - 65536) : v;
}

int drv_rgb(int r, int g, int b) {
    return ((r & 255) << 16) | ((g & 255) << 8) | (b & 255);
}

int drv_fb_width(void) {
    fb_ensure_map();
    return peek(GFX_WIN_BASE + 0);
}

int drv_fb_height(void) {
    fb_ensure_map();
    return peek(GFX_WIN_BASE + 1);
}

void drv_fb_set_mode(int w, int h) {
    fb_ensure_map();
    poke(GFX_WIN_BASE + 6, w);
    poke(GFX_WIN_BASE + 7, h);
    poke(GFX_WIN_BASE + 2, 5);
}

void drv_fb_clear(int color) {
    fb_ensure_map();
    poke(GFX_WIN_BASE + 8, color);
    poke(GFX_WIN_BASE + 2, 2);
}

void drv_fb_rect(int x, int y, int w, int h, int color) {
    if (w <= 0 || h <= 0) return;
    fb_ensure_map();
    poke(GFX_WIN_BASE + 4, x);
    poke(GFX_WIN_BASE + 5, y);
    poke(GFX_WIN_BASE + 6, w);
    poke(GFX_WIN_BASE + 7, h);
    poke(GFX_WIN_BASE + 8, color);
    poke(GFX_WIN_BASE + 2, 3);
}

void drv_fb_box(int x, int y, int w, int h, int color) {
    if (w <= 0 || h <= 0) return;
    fb_ensure_map();
    poke(GFX_WIN_BASE + 8, color);
    /* top edge */
    poke(GFX_WIN_BASE + 4, x);
    poke(GFX_WIN_BASE + 5, y);
    poke(GFX_WIN_BASE + 6, w);
    poke(GFX_WIN_BASE + 7, 1);
    poke(GFX_WIN_BASE + 2, 3);
    /* bottom edge */
    if (h > 1) {
        poke(GFX_WIN_BASE + 5, y + h - 1);
        poke(GFX_WIN_BASE + 2, 3);
    }
    /* left / right edges (non-overlapping with top/bottom) */
    if (h > 2) {
        poke(GFX_WIN_BASE + 5, y + 1);
        poke(GFX_WIN_BASE + 6, 1);
        poke(GFX_WIN_BASE + 7, h - 2);
        poke(GFX_WIN_BASE + 2, 3);
        if (w > 1) {
            poke(GFX_WIN_BASE + 4, x + w - 1);
            poke(GFX_WIN_BASE + 2, 3);
        }
    }
}

void drv_fb_char(int x, int y, int ch, int fg, int bg) {
    fb_ensure_map();
    poke(GFX_WIN_BASE + 4, x);
    poke(GFX_WIN_BASE + 5, y);
    poke(GFX_WIN_BASE + 8, fg);
    poke(GFX_WIN_BASE + 9, bg);
    poke(GFX_WIN_BASE + 10, ch);
    poke(GFX_WIN_BASE + 2, 4);
}

void drv_fb_text(int x, int y, const char *s, int fg, int bg) {
    fb_ensure_map();
    poke(GFX_WIN_BASE + 4, x);
    poke(GFX_WIN_BASE + 5, y);
    poke(GFX_WIN_BASE + 8, fg);
    poke(GFX_WIN_BASE + 9, bg);
    int i = 0;
    while (s[i]) {
        poke(GFX_WIN_BASE + 10, s[i]);
        poke(GFX_WIN_BASE + 2, 4);
        i++;
    }
}

void drv_fb_batch(const int *cmds, int nwords) {
    if (!cmds || nwords <= 0) return;
    fb_ensure_map();
    int last_fg = -1;
    int last_bg = -1;
    int i = 0;
    while (i < nwords) {
        int w0 = cmds[i];
        int op = w0 & 0xFF;
        if (op == 1) { /* CLEAR: [op, col] */
            if (i + 2 > nwords) break;
            int c = cmds[i + 1];
            if (c != last_fg) { poke(GFX_WIN_BASE + 8, c); last_fg = c; }
            poke(GFX_WIN_BASE + 2, 2);
            i += 2;
        } else if (op == 2) { /* RECT: [op, xy, wh, col] */
            if (i + 4 > nwords) break;
            int xy = cmds[i + 1];
            int wh = cmds[i + 2];
            int c  = cmds[i + 3];
            int x  = fb_s16(xy >> 16);
            int y  = fb_s16(xy);
            int w  = (wh >> 16) & 0xFFFF;
            int h  = wh & 0xFFFF;
            if (w > 0 && h > 0) {
                poke(GFX_WIN_BASE + 4, x);
                poke(GFX_WIN_BASE + 5, y);
                poke(GFX_WIN_BASE + 6, w);
                poke(GFX_WIN_BASE + 7, h);
                if (c != last_fg) { poke(GFX_WIN_BASE + 8, c); last_fg = c; }
                poke(GFX_WIN_BASE + 2, 3);
            }
            i += 4;
        } else if (op == 3) { /* BOX: [op, xy, wh, col] */
            if (i + 4 > nwords) break;
            int xy = cmds[i + 1];
            int wh = cmds[i + 2];
            int c  = cmds[i + 3];
            int x  = fb_s16(xy >> 16);
            int y  = fb_s16(xy);
            int w  = (wh >> 16) & 0xFFFF;
            int h  = wh & 0xFFFF;
            if (w > 0 && h > 0) {
                if (c != last_fg) { poke(GFX_WIN_BASE + 8, c); last_fg = c; }
                poke(GFX_WIN_BASE + 4, x);
                poke(GFX_WIN_BASE + 5, y);
                poke(GFX_WIN_BASE + 6, w);
                poke(GFX_WIN_BASE + 7, 1);
                poke(GFX_WIN_BASE + 2, 3);
                if (h > 1) {
                    poke(GFX_WIN_BASE + 5, y + h - 1);
                    poke(GFX_WIN_BASE + 2, 3);
                }
                if (h > 2) {
                    poke(GFX_WIN_BASE + 5, y + 1);
                    poke(GFX_WIN_BASE + 6, 1);
                    poke(GFX_WIN_BASE + 7, h - 2);
                    poke(GFX_WIN_BASE + 2, 3);
                    if (w > 1) {
                        poke(GFX_WIN_BASE + 4, x + w - 1);
                        poke(GFX_WIN_BASE + 2, 3);
                    }
                }
            }
            i += 4;
        } else if (op == 4) { /* CHAR: [op | (ch<<8), xy, fg, bg] */
            if (i + 4 > nwords) break;
            int ch = (w0 >> 8) & 0xFF;
            int xy = cmds[i + 1];
            int fg = cmds[i + 2];
            int bg = cmds[i + 3];
            poke(GFX_WIN_BASE + 4, fb_s16(xy >> 16));
            poke(GFX_WIN_BASE + 5, fb_s16(xy));
            if (fg != last_fg) { poke(GFX_WIN_BASE + 8, fg); last_fg = fg; }
            if (bg != last_bg) { poke(GFX_WIN_BASE + 9, bg); last_bg = bg; }
            poke(GFX_WIN_BASE + 10, ch);
            poke(GFX_WIN_BASE + 2, 4);
            i += 4;
        } else if (op == 5) { /* TEXTN: [op | (len<<8), xy, fg, bg, packed...] */
            int len = (w0 >> 8) & 0xFFF;
            int npack = (len + 3) >> 2;
            if (i + 4 + npack > nwords) break;
            int xy = cmds[i + 1];
            int fg = cmds[i + 2];
            int bg = cmds[i + 3];
            poke(GFX_WIN_BASE + 4, fb_s16(xy >> 16));
            poke(GFX_WIN_BASE + 5, fb_s16(xy));
            if (fg != last_fg) { poke(GFX_WIN_BASE + 8, fg); last_fg = fg; }
            if (bg != last_bg) { poke(GFX_WIN_BASE + 9, bg); last_bg = bg; }
            int rem = len;
            int p;
            for (p = 0; p < npack; p++) {
                int pw = cmds[i + 4 + p];
                int b;
                for (b = 0; b < 4 && rem > 0; b++) {
                    poke(GFX_WIN_BASE + 10, (pw >> (b << 3)) & 0xFF);
                    poke(GFX_WIN_BASE + 2, 4);
                    rem--;
                }
            }
            i += 4 + npack;
        } else if (op == 6) { /* PRESENT: [op] */
            poke(GFX_WIN_BASE + 2, 1);
            i += 1;
        } else {
            break;
        }
    }
}

void drv_fb_present(void) {
    fb_ensure_map();
    poke(GFX_WIN_BASE + 2, 1);
}

int drv_ps2_count(void) {
    ps2_ensure_map();
    return peek(GFX_WIN_BASE + 0);
}

int drv_ps2_pop(void) {
    ps2_ensure_map();
    return peek(GFX_WIN_BASE + 1);
}

int drv_ps2_wait(void) {
    ps2_ensure_map();
    return peek(GFX_WIN_BASE + 2);
}
