/* ============================================================================
 * MAYNIX Snake (`apps/snake.c` -> `/bin/snake`)
 *   Controls: Arrows / WASD = Steer, R = Restart, Q / ESC = Quit
 * ============================================================================ */

#include "../include/libc/gfx.h"

#define W_SCR   640
#define H_SCR   480
#define HUD_H   28
#define GRID_W  30
#define GRID_H  21
#define CELL    20
#define OFF_X   20
#define OFF_Y   42
#define MAX_LEN 630

static int g_sx[MAX_LEN];
static int g_sy[MAX_LEN];
static int g_len;
static int g_dir;      /* 0=R, 1=D, 2=L, 3=U */
static int g_ndir;
static int g_fx;
static int g_fy;
static int g_score;
static int g_best;
static int g_dead;
static int g_need_full;
static int g_gameover_drawn;

static void snake_spawn_food(void) {
    int tries = 0;
    while (tries < 200) {
        int fx = rng_mod(GRID_W);
        int fy = rng_mod(GRID_H);
        int ok = 1, i;
        for (i = 0; i < g_len; i++) {
            if (g_sx[i] == fx && g_sy[i] == fy) { ok = 0; break; }
        }
        if (ok) { g_fx = fx; g_fy = fy; return; }
        tries++;
    }
    g_fx = 0; g_fy = 0;
}

static void snake_reset(void) {
    g_len   = 4;
    g_dir   = 0;
    g_ndir  = 0;
    g_score = 0;
    g_dead  = 0;
    g_need_full = 1;
    g_gameover_drawn = 0;
    int i;
    for (i = 0; i < g_len; i++) {
        g_sx[i] = 10 - i;
        g_sy[i] = 10;
    }
    snake_spawn_food();
}

static void snake_draw_cell_bg(int x, int y) {
    int col = (((x + y) & 1) == 0) ? rgb(24, 36, 54) : rgb(20, 30, 46);
    gfx_rect(OFF_X + x * CELL, OFF_Y + y * CELL, CELL, CELL, col);
}

static void snake_draw_apple(void) {
    int ax = OFF_X + g_fx * CELL;
    int ay = OFF_Y + g_fy * CELL;
    gfx_rect(ax + 3, ay + 4, CELL - 6, CELL - 6, rgb(235, 64, 64));
    gfx_rect(ax + 6, ay + 6, 4, 4, rgb(255, 150, 150));
    gfx_rect(ax + 9, ay + 1, 4, 4, rgb(88, 212, 88));
}

static void snake_draw_seg(int i) {
    int px = OFF_X + g_sx[i] * CELL;
    int py = OFF_Y + g_sy[i] * CELL;
    int c_wht = rgb(255, 255, 255);
    int col = (i == 0) ? rgb(80, 240, 110) : ((i & 1) ? rgb(46, 196, 82) : rgb(36, 168, 68));
    gfx_rect(px + 1, py + 1, CELL - 2, CELL - 2, col);
    if (i == 0) {
        int ex1 = px + 12, ey1 = py + 4, ex2 = px + 12, ey2 = py + 12;
        if (g_dir == 2) { ex1 = px + 4; ex2 = px + 4; }
        else if (g_dir == 1) { ex1 = px + 4; ey1 = py + 12; ex2 = px + 12; ey2 = py + 12; }
        else if (g_dir == 3) { ex1 = px + 4; ey1 = py + 4;  ex2 = px + 12; ey2 = py + 4; }
        gfx_rect(ex1, ey1, 4, 4, c_wht);
        gfx_rect(ex2, ey2, 4, 4, c_wht);
        gfx_rect(ex1 + 1, ey1 + 1, 2, 2, rgb(16, 16, 16));
        gfx_rect(ex2 + 1, ey2 + 1, 2, 2, rgb(16, 16, 16));
    }
}

static void snake_draw_hud_scores(void) {
    int c_hud = rgb(24, 36, 56);
    gfx_rect(164, 8, 56, 12, c_hud);
    gfx_int(164, 10, g_score, rgb(120, 255, 140), c_hud);
    gfx_rect(271, 8, 64, 12, c_hud);
    gfx_int(271, 10, g_best, rgb(255, 210, 100), c_hud);
}

static void snake_draw_gameover(void) {
    int c_wht = rgb(255, 255, 255);
    gfx_rect(185, 190, 270, 74, rgb(44, 18, 22));
    gfx_box(185, 190, 270, 74, rgb(255, 96, 96));
    gfx_text(274, 204, "GAME OVER!", rgb(255, 120, 120), rgb(44, 18, 22));
    gfx_text(224, 224, "FINAL SCORE:", c_wht, rgb(44, 18, 22));
    gfx_int(326, 224, g_score, rgb(255, 224, 96), rgb(44, 18, 22));
    gfx_text(218, 244, "R/SPACE:Retry  Q:Quit", rgb(210, 210, 220), rgb(44, 18, 22));
}

static void snake_draw_full(void) {
    int c_bg  = rgb(14, 20, 32);
    int c_brd = rgb(20, 30, 46);
    int c_hud = rgb(24, 36, 56);
    int c_wht = rgb(255, 255, 255);

    gfx_clear(c_bg);
    /* HUD */
    gfx_rect(0, 0, W_SCR, HUD_H, c_hud);
    gfx_text(12, 10, "SNAKE", rgb(110, 245, 130), c_hud);
    gfx_text(110, 10, "SCORE:", c_wht, c_hud);
    gfx_int(164, 10, g_score, rgb(120, 255, 140), c_hud);
    gfx_text(225, 10, "BEST:", c_wht, c_hud);
    gfx_int(271, 10, g_best, rgb(255, 210, 100), c_hud);
    gfx_text(365, 10, "WASD/Arrows:Move R:Reset Q:Quit", rgb(180, 200, 224), c_hud);

    /* Arena */
    gfx_rect(OFF_X, OFF_Y, GRID_W * CELL, GRID_H * CELL, c_brd);
    gfx_box(OFF_X - 2, OFF_Y - 2, GRID_W * CELL + 4, GRID_H * CELL + 4, rgb(64, 108, 170));

    /* Subtle checkerboard */
    int x, y;
    for (y = 0; y < GRID_H; y++) {
        for (x = 0; x < GRID_W; x++) {
            if (((x + y) & 1) == 0) {
                gfx_rect(OFF_X + x * CELL, OFF_Y + y * CELL, CELL, CELL, rgb(24, 36, 54));
            }
        }
    }

    snake_draw_apple();
    int i;
    for (i = g_len - 1; i >= 0; i--) snake_draw_seg(i);
    if (g_dead) {
        snake_draw_gameover();
        g_gameover_drawn = 1;
    }
    gfx_present();
    g_need_full = 0;
}

int main(void) {
    int demo = 0;
    if (sys_argc() > 1) {
        char *a1 = (char *)sys_argv(1);
        if (a1 && a1[0] == '-' && a1[1] == 'd') demo = 1;
    }

    if (gfx_width() < W_SCR || gfx_height() < H_SCR) gfx_set_mode(W_SCR, H_SCR);
    rng_seed(ticks() ^ 0x5A17E);
    g_best = 0;
    snake_reset();

    if (demo) {
        g_len = 8;
        g_score = 40;
        g_best = 120;
        int k;
        for (k = 0; k < 5; k++) { g_sx[k] = 14 - k; g_sy[k] = 10; }
        for (k = 5; k < 8; k++) { g_sx[k] = 10; g_sy[k] = 10 + (k - 4); }
        g_fx = 20; g_fy = 10;
        snake_draw_full();
        puts("snake: 640x480 demo frame OK\n");
        return 0;
    }

    snake_draw_full();
    while (1) {
        while (ps2_count() > 0) {
            int ev = ps2_pop();
            int et = ev_type(ev);
            if (et == EV_QUIT) return 0;
            if (et != EV_KEY_DOWN) continue;
            int k = ev_key(ev);
            if (k == 'q' || k == 'Q' || k == KEY_ESC) return 0;
            if (k == 'r' || k == 'R' || (g_dead && k == ' ')) { snake_reset(); continue; }
            if ((k == KEY_RIGHT || k == 'd' || k == 'D') && g_dir != 2) g_ndir = 0;
            if ((k == KEY_DOWN  || k == 's' || k == 'S') && g_dir != 3) g_ndir = 1;
            if ((k == KEY_LEFT  || k == 'a' || k == 'A') && g_dir != 0) g_ndir = 2;
            if ((k == KEY_UP    || k == 'w' || k == 'W') && g_dir != 1) g_ndir = 3;
        }

        if (g_need_full) {
            snake_draw_full();
        } else if (!g_dead) {
            g_dir = g_ndir;
            int nx = g_sx[0];
            int ny = g_sy[0];
            if (g_dir == 0) nx++;
            else if (g_dir == 1) ny++;
            else if (g_dir == 2) nx--;
            else ny--;

            if (nx < 0 || nx >= GRID_W || ny < 0 || ny >= GRID_H) {
                g_dead = 1;
            } else {
                int i;
                for (i = 0; i < g_len - 1; i++) {
                    if (g_sx[i] == nx && g_sy[i] == ny) { g_dead = 1; break; }
                }
            }

            if (!g_dead) {
                int ate = (nx == g_fx && ny == g_fy);
                int old_tx = g_sx[g_len - 1];
                int old_ty = g_sy[g_len - 1];
                if (ate && g_len < MAX_LEN) g_len++;
                int i;
                for (i = g_len - 1; i > 0; i--) {
                    g_sx[i] = g_sx[i - 1];
                    g_sy[i] = g_sy[i - 1];
                }
                g_sx[0] = nx;
                g_sy[0] = ny;
                if (!ate) snake_draw_cell_bg(old_tx, old_ty);
                if (g_len > 1) snake_draw_seg(1);
                snake_draw_seg(0);
                if (ate) {
                    g_score += 10;
                    if (g_score > g_best) g_best = g_score;
                    snake_spawn_food();
                    snake_draw_apple();
                    snake_draw_hud_scores();
                }
                gfx_present();
            } else if (!g_gameover_drawn) {
                snake_draw_gameover();
                g_gameover_drawn = 1;
                gfx_present();
            }
        }

        if (g_dead && g_gameover_drawn && !g_need_full) {
            int ev = ps2_wait();
            int et = ev_type(ev);
            if (et == EV_QUIT) return 0;
            if (et == EV_KEY_DOWN) {
                int k = ev_key(ev);
                if (k == 'q' || k == 'Q' || k == KEY_ESC) return 0;
                if (k == 'r' || k == 'R' || k == ' ') { snake_reset(); }
            }
            continue;
        }
        int step_cyc = 300000 - g_score * 1000;
        if (step_cyc < 110000) step_cyc = 110000;
        delay_cyc(step_cyc);
    }
    return 0;
}
