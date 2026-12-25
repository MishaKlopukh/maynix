#ifndef MAYNIX_DRV_FB_H
#define MAYNIX_DRV_FB_H

#include "../kernel/vmm.h"

/* ============================================================================
 * MAYNIX Framebuffer / 2D Blitter (Tile 0x800) & PS/2 Input (Tile 0x900)
 *   Tile 0x800 Register Map (matches emu/mod_fb.c & rtl/mayn_fb.sv):
 *     +2: CMD  (1=PRESENT, 2=CLEAR, 3=FILL_RECT, 4=DRAW_CHAR)
 *     +3: FRAME_COUNT
 *     +4: X, +5: Y, +6: W, +7: H
 *     +8: FG_COLOR (0x00RRGGBB), +9: BG_COLOR (0x01000000 = transparent)
 *     +10: CHAR
 * ============================================================================ */

static int drv_rgb(int r, int g, int b) {
    return ((r & 255) << 16) | ((g & 255) << 8) | (b & 255);
}

static void drv_fb_clear(int color) {
    vmm_map_win(GFX_WIN, TILE_FB, 0);
    poke(GFX_WIN_BASE + 8, color);
    poke(GFX_WIN_BASE + 2, 2); /* CLEAR */
}

static void drv_fb_rect(int x, int y, int w, int h, int color) {
    vmm_map_win(GFX_WIN, TILE_FB, 0);
    poke(GFX_WIN_BASE + 4, x);
    poke(GFX_WIN_BASE + 5, y);
    poke(GFX_WIN_BASE + 6, w);
    poke(GFX_WIN_BASE + 7, h);
    poke(GFX_WIN_BASE + 8, color);
    poke(GFX_WIN_BASE + 2, 3); /* FILL_RECT */
}

static void drv_fb_char(int x, int y, int ch, int fg, int bg) {
    vmm_map_win(GFX_WIN, TILE_FB, 0);
    poke(GFX_WIN_BASE + 4, x);
    poke(GFX_WIN_BASE + 5, y);
    poke(GFX_WIN_BASE + 8, fg);
    poke(GFX_WIN_BASE + 9, bg);
    poke(GFX_WIN_BASE + 10, ch);
    poke(GFX_WIN_BASE + 2, 4); /* DRAW_CHAR */
}

static void drv_fb_text(int x, int y, const char *s, int fg, int bg) {
    vmm_map_win(GFX_WIN, TILE_FB, 0);
    poke(GFX_WIN_BASE + 4, x);
    poke(GFX_WIN_BASE + 5, y);
    poke(GFX_WIN_BASE + 8, fg);
    poke(GFX_WIN_BASE + 9, bg);
    int i = 0;
    while (s[i]) {
        poke(GFX_WIN_BASE + 10, s[i]);
        poke(GFX_WIN_BASE + 2, 4); /* DRAW_CHAR auto-advances X by 8 */
        i++;
    }
}

static void drv_fb_present(void) {
    vmm_map_win(GFX_WIN, TILE_FB, 0);
    poke(GFX_WIN_BASE + 2, 1); /* PRESENT */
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
