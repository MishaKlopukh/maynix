#include "fb.h"
#include "../kernel/vmm.h"

int drv_rgb(int r, int g, int b) {
    return ((r & 255) << 16) | ((g & 255) << 8) | (b & 255);
}

int drv_fb_width(void) {
    vmm_map_win(GFX_WIN, TILE_FB, 0);
    return peek(GFX_WIN_BASE + 0);
}

int drv_fb_height(void) {
    vmm_map_win(GFX_WIN, TILE_FB, 0);
    return peek(GFX_WIN_BASE + 1);
}

void drv_fb_set_mode(int w, int h) {
    vmm_map_win(GFX_WIN, TILE_FB, 0);
    poke(GFX_WIN_BASE + 6, w);
    poke(GFX_WIN_BASE + 7, h);
    poke(GFX_WIN_BASE + 2, 5);
}

void drv_fb_clear(int color) {
    vmm_map_win(GFX_WIN, TILE_FB, 0);
    poke(GFX_WIN_BASE + 8, color);
    poke(GFX_WIN_BASE + 2, 2);
}

void drv_fb_rect(int x, int y, int w, int h, int color) {
    if (w <= 0 || h <= 0) return;
    vmm_map_win(GFX_WIN, TILE_FB, 0);
    poke(GFX_WIN_BASE + 4, x);
    poke(GFX_WIN_BASE + 5, y);
    poke(GFX_WIN_BASE + 6, w);
    poke(GFX_WIN_BASE + 7, h);
    poke(GFX_WIN_BASE + 8, color);
    poke(GFX_WIN_BASE + 2, 3);
}

void drv_fb_box(int x, int y, int w, int h, int color) {
    drv_fb_rect(x, y, w, 1, color);
    drv_fb_rect(x, y + h - 1, w, 1, color);
    drv_fb_rect(x, y, 1, h, color);
    drv_fb_rect(x + w - 1, y, 1, h, color);
}

void drv_fb_char(int x, int y, int ch, int fg, int bg) {
    vmm_map_win(GFX_WIN, TILE_FB, 0);
    poke(GFX_WIN_BASE + 4, x);
    poke(GFX_WIN_BASE + 5, y);
    poke(GFX_WIN_BASE + 8, fg);
    poke(GFX_WIN_BASE + 9, bg);
    poke(GFX_WIN_BASE + 10, ch);
    poke(GFX_WIN_BASE + 2, 4);
}

void drv_fb_text(int x, int y, const char *s, int fg, int bg) {
    vmm_map_win(GFX_WIN, TILE_FB, 0);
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

void drv_fb_present(void) {
    vmm_map_win(GFX_WIN, TILE_FB, 0);
    poke(GFX_WIN_BASE + 2, 1);
}

int drv_ps2_count(void) {
    vmm_map_win(GFX_WIN, TILE_PS2, 0);
    return peek(GFX_WIN_BASE + 0);
}

int drv_ps2_pop(void) {
    vmm_map_win(GFX_WIN, TILE_PS2, 0);
    return peek(GFX_WIN_BASE + 1);
}

int drv_ps2_wait(void) {
    vmm_map_win(GFX_WIN, TILE_PS2, 0);
    return peek(GFX_WIN_BASE + 2);
}
