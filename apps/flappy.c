/* ============================================================================
 * MAYNIX Flappy Bird (`apps/flappy.c` -> `/bin/flappy`)
 *   Controls: SPACE / UP / W / Left-Click = Flap, R = Restart, Q / ESC = Quit
 * ============================================================================ */

#include "../include/libc/gfx.h"

#define W_SCR     640
#define H_SCR     480
#define HUD_H     28
#define GND_Y     432
#define BIRD_X    150
#define BIRD_SZ   20
#define PIPE_W    54
#define PIPE_GAP  118
#define NUM_PIPES 3

static int g_by;      /* bird y * 16 (fixed point) */
static int g_bvy;     /* bird vy * 16 */
static int g_px[NUM_PIPES];
static int g_pgap[NUM_PIPES];
static int g_pscored[NUM_PIPES];
static int g_score;
static int g_best;
static int g_state;   /* 0=ready, 1=playing, 2=gameover */
static int g_scroll;
static int g_cloud_scroll;
static int g_last_score;
static int g_last_best;
static int g_gameover_drawn;

static void flappy_reset(void) {
    g_by    = 220 * 16;
    g_bvy   = 0;
    g_score = 0;
    g_state = 0;
    g_gameover_drawn = 0;
    int i;
    for (i = 0; i < NUM_PIPES; i++) {
        g_px[i]      = 420 + i * 230;
        g_pgap[i]    = HUD_H + 55 + rng_mod(GND_Y - HUD_H - PIPE_GAP - 110);
        g_pscored[i] = 0;
    }
}

static void flappy_draw_hud(int full) {
    int c_hud = rgb(24, 36, 56);
    int c_wht = rgb(255, 255, 255);
    if (full) {
        gfx_rect(0, 0, W_SCR, HUD_H, c_hud);
        gfx_text(12, 10, "FLAPPY BIRD", rgb(255, 224, 96), c_hud);
        gfx_text(160, 10, "SCORE:", c_wht, c_hud);
        gfx_int(214, 10, g_score, rgb(120, 255, 140), c_hud);
        gfx_text(280, 10, "BEST:", c_wht, c_hud);
        gfx_int(326, 10, g_best, rgb(255, 210, 100), c_hud);
        gfx_text(420, 10, "SPACE:Flap R:Reset Q:Quit", rgb(180, 200, 224), c_hud);
        g_last_score = g_score;
        g_last_best  = g_best;
    } else {
        if (g_score != g_last_score) {
            gfx_rect(214, 8, 58, 12, c_hud);
            gfx_int(214, 10, g_score, rgb(120, 255, 140), c_hud);
            g_last_score = g_score;
        }
        if (g_best != g_last_best) {
            gfx_rect(326, 8, 72, 12, c_hud);
            gfx_int(326, 10, g_best, rgb(255, 210, 100), c_hud);
            g_last_best = g_best;
        }
    }
}

static void flappy_draw_frame(int full) {
    int c_sky   = rgb(92, 184, 232);
    int c_cloud = rgb(235, 246, 255);
    int c_pipe  = rgb(56, 176, 68);
    int c_pipe2 = rgb(36, 132, 46);
    int c_gnd   = rgb(214, 194, 128);
    int c_grass = rgb(88, 192, 64);
    int c_wht   = rgb(255, 255, 255);

    /* Sky & clouds (no smod syscall) */
    gfx_rect(0, HUD_H, W_SCR, GND_Y - HUD_H, c_sky);
    int ci;
    for (ci = 0; ci < 4; ci++) {
        int cx = ci * 180 + 640 - g_cloud_scroll;
        while (cx >= 700) cx -= 700;
        while (cx < 0) cx += 700;
        cx -= 60;
        int cy = 72 + (ci & 1) * 44;
        gfx_rect(cx, cy, 68, 20, c_cloud);
        gfx_rect(cx + 12, cy - 10, 42, 12, c_cloud);
    }

    /* Pipes */
    int i;
    for (i = 0; i < NUM_PIPES; i++) {
        int x = g_px[i];
        int gy = g_pgap[i];
        int th = gy - HUD_H;
        if (th > 0) {
            gfx_rect(x, HUD_H, PIPE_W, th, c_pipe);
            gfx_rect(x - 4, gy - 16, PIPE_W + 8, 16, c_pipe2);
            gfx_box(x, HUD_H, PIPE_W, th, rgb(24, 96, 32));
        }
        int by2 = gy + PIPE_GAP;
        int bh = GND_Y - by2;
        if (bh > 0) {
            gfx_rect(x, by2, PIPE_W, bh, c_pipe);
            gfx_rect(x - 4, by2, PIPE_W + 8, 16, c_pipe2);
            gfx_box(x, by2, PIPE_W, bh, rgb(24, 96, 32));
        }
    }

    /* Scrolling Ground (static dirt drawn only on full redraw) */
    gfx_rect(0, GND_Y, W_SCR, 10, c_grass);
    if (full) gfx_rect(0, GND_Y + 10, W_SCR, H_SCR - GND_Y - 10, c_gnd);
    int gx;
    for (gx = -(g_scroll & 31); gx < W_SCR; gx += 32) {
        gfx_rect(gx, GND_Y, 16, 10, rgb(66, 162, 48));
    }

    /* Bird */
    int by = g_by >> 4;
    gfx_rect(BIRD_X, by, BIRD_SZ, BIRD_SZ, rgb(250, 210, 40));
    gfx_box(BIRD_X, by, BIRD_SZ, BIRD_SZ, rgb(160, 110, 10));
    int wy = (g_bvy < 0) ? (by + 4) : (by + 9);
    gfx_rect(BIRD_X + 2, wy, 10, 6, rgb(255, 240, 150));
    gfx_rect(BIRD_X + 12, by + 3, 6, 6, c_wht);
    gfx_rect(BIRD_X + 15, by + 5, 3, 3, rgb(16, 16, 16));
    gfx_rect(BIRD_X + BIRD_SZ, by + 9, 7, 5, rgb(240, 104, 32));

    flappy_draw_hud(full);

    /* Overlay messages */
    if (g_state == 0) {
        gfx_rect(175, 170, 290, 64, rgb(24, 36, 56));
        gfx_box(175, 170, 290, 64, rgb(255, 220, 96));
        gfx_text(215, 186, "PRESS SPACE OR CLICK", c_wht, rgb(24, 36, 56));
        gfx_text(245, 208, "TO START FLYING!", rgb(120, 255, 140), rgb(24, 36, 56));
    } else if (g_state == 2) {
        gfx_rect(185, 166, 270, 78, rgb(44, 18, 22));
        gfx_box(185, 166, 270, 78, rgb(255, 96, 96));
        gfx_text(272, 180, "GAME OVER!", rgb(255, 120, 120), rgb(44, 18, 22));
        gfx_text(220, 202, "SCORE:", c_wht, rgb(44, 18, 22));
        gfx_int(274, 202, g_score, rgb(255, 224, 96), rgb(44, 18, 22));
        gfx_text(210, 222, "SPACE/R:Retry  Q:Quit", rgb(210, 210, 220), rgb(44, 18, 22));
        g_gameover_drawn = 1;
    }

    gfx_present();
}

int main(void) {
    int demo = 0;
    if (sys_argc() > 1) {
        char *a1 = (char *)sys_argv(1);
        if (a1 && a1[0] == '-' && a1[1] == 'd') demo = 1;
    }

    if (gfx_width() < W_SCR || gfx_height() < H_SCR) gfx_set_mode(W_SCR, H_SCR);
    rng_seed(ticks() ^ 0x51A9F);
    g_best = 0;
    g_scroll = 0;
    g_cloud_scroll = 0;
    flappy_reset();

    if (demo) {
        g_state = 1;
        g_score = 7;
        g_best = 12;
        g_by = 205 * 16;
        g_bvy = -24;
        g_px[0] = 280; g_pgap[0] = 160;
        g_px[1] = 510; g_pgap[1] = 220;
        flappy_draw_frame(1);
        puts("flappy: 640x480 demo frame OK\n");
        return 0;
    }

    flappy_draw_frame(1);
    while (1) {
        int flap = 0;
        int need_full = 0;
        if (g_state == 2 && g_gameover_drawn) {
            int ev = ps2_wait();
            int et = ev_type(ev);
            if (et == EV_QUIT) return 0;
            if (et == EV_MOUSE_DOWN) {
                flap = 1;
            } else if (et == EV_KEY_DOWN) {
                int k = ev_key(ev);
                if (k == 'q' || k == 'Q' || k == KEY_ESC) return 0;
                if (k == 'r' || k == 'R') { flappy_reset(); need_full = 1; }
                else if (k == ' ' || k == KEY_UP || k == 'w' || k == 'W') flap = 1;
            }
        } else {
            while (ps2_count() > 0) {
                int ev = ps2_pop();
                int et = ev_type(ev);
                if (et == EV_QUIT) return 0;
                if (et == EV_MOUSE_DOWN) {
                    flap = 1;
                } else if (et == EV_KEY_DOWN) {
                    int k = ev_key(ev);
                    if (k == 'q' || k == 'Q' || k == KEY_ESC) return 0;
                    if (k == 'r' || k == 'R') { flappy_reset(); need_full = 1; continue; }
                    if (k == ' ' || k == KEY_UP || k == 'w' || k == 'W') flap = 1;
                }
            }
        }

        if (flap) {
            if (g_state == 0) { g_state = 1; g_bvy = -104; }
            else if (g_state == 1) { g_bvy = -104; }
            else if (g_state == 2) { flappy_reset(); g_state = 1; g_bvy = -104; need_full = 1; }
        }

        if (g_state == 1) {
            g_scroll += 3;
            g_cloud_scroll += 1;
            if (g_cloud_scroll >= 700) g_cloud_scroll -= 700;
            g_bvy += 9;
            if (g_bvy > 140) g_bvy = 140;
            g_by += g_bvy;

            int by = g_by >> 4;
            if (by < HUD_H) { by = HUD_H; g_by = by << 4; g_bvy = 0; }
            if (by + BIRD_SZ >= GND_Y) { g_state = 2; }

            int i;
            for (i = 0; i < NUM_PIPES; i++) {
                g_px[i] -= 4;
                if (!g_pscored[i] && g_px[i] + PIPE_W < BIRD_X) {
                    g_pscored[i] = 1;
                    g_score++;
                    if (g_score > g_best) g_best = g_score;
                }
                if (g_px[i] + PIPE_W < -8) {
                    int maxx = g_px[0];
                    int j;
                    for (j = 1; j < NUM_PIPES; j++) if (g_px[j] > maxx) maxx = g_px[j];
                    g_px[i] = maxx + 230;
                    g_pgap[i] = HUD_H + 55 + rng_mod(GND_Y - HUD_H - PIPE_GAP - 110);
                    g_pscored[i] = 0;
                }
                /* Collision check */
                if (BIRD_X + BIRD_SZ - 2 > g_px[i] && BIRD_X + 2 < g_px[i] + PIPE_W) {
                    if (by + 2 < g_pgap[i] || by + BIRD_SZ - 2 > g_pgap[i] + PIPE_GAP) {
                        g_state = 2;
                    }
                }
            }
        } else if (g_state == 0) {
            g_scroll += 2;
            g_cloud_scroll += 1;
            if (g_cloud_scroll >= 700) g_cloud_scroll -= 700;
        }

        if (g_state != 2 || !g_gameover_drawn || need_full) {
            flappy_draw_frame(need_full);
        }
        delay_cyc(120000);
    }
    return 0;
}
