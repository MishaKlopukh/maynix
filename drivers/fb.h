#ifndef MAYNIX_DRV_FB_H
#define MAYNIX_DRV_FB_H

#include "../kernel/vmm.h"

/* ============================================================================
 * MAYNIX Framebuffer / 2D Blitter (Tile 0x800) & PS/2 Input (Tile 0x900)
 * ============================================================================ */

static int drv_rgb(int r, int g, int b) {
    return ((r & 255) << 16) | ((g & 255) << 8) | (b & 255);
}

static void drv_fb_clear(int color) {
    vmm_map_win(GFX_WIN, TILE_FB, 0);
    poke(GFX_WIN_BASE + 4, color);
    poke(GFX_WIN_BASE + 8, 1); /* CLEAR */
}

static void drv_fb_rect(int x, int y, int w, int h, int color) {
    vmm_map_win(GFX_WIN, TILE_FB, 0);
    poke(GFX_WIN_BASE + 0, x);
    poke(GFX_WIN_BASE + 1, y);
    poke(GFX_WIN_BASE + 2, w);
    poke(GFX_WIN_BASE + 3, h);
    poke(GFX_WIN_BASE + 4, color);
    poke(GFX_WIN_BASE + 8, 2); /* FILL_RECT */
}

static void drv_fb_char(int x, int y, int ch, int fg, int bg) {
    vmm_map_win(GFX_WIN, TILE_FB, 0);
    poke(GFX_WIN_BASE + 0, x);
    poke(GFX_WIN_BASE + 1, y);
    poke(GFX_WIN_BASE + 4, fg);
    poke(GFX_WIN_BASE + 5, bg);
    poke(GFX_WIN_BASE + 6, ch);
    poke(GFX_WIN_BASE + 8, 3); /* DRAW_CHAR */
}

static void drv_fb_text(int x, int y, const char *s, int fg, int bg) {
    int i = 0;
    while (s[i]) {
        drv_fb_char(x + i * 8, y, s[i], fg, bg);
        i++;
    }
}

static void drv_fb_present(void) {
    vmm_map_win(GFX_WIN, TILE_FB, 0);
    poke(GFX_WIN_BASE + 8, 4); /* PRESENT */
}

static int drv_ps2_count(void) {
    vmm_map_win(GFX_WIN, TILE_PS2, 0);
    return peek(GFX_WIN_BASE + 0);
}

static int drv_ps2_pop(void) {
    vmm_map_win(GFX_WIN, TILE_PS2, 0);
    return peek(GFX_WIN_BASE + 1);
}

#endif
