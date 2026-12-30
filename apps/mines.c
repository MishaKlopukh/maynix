/* ============================================================================
 * MAYNIX Minesweeper (`apps/mines.c` -> `/bin/mines`)
 *   Controls: Left-Click / Space = Reveal, Right-Click / F = Flag,
 *             Arrows/WASD = Move Cursor, R = Reset, Q / ESC = Quit
 * ============================================================================ */

#include "../include/libc/gfx.h"

#define W_SCR    640
#define H_SCR    480
#define HUD_H    34
#define COLS     16
#define ROWS     12
#define NCELLS   192
#define NMINES   30
#define TILE     30
#define BOARD_X  80
#define BOARD_Y  64

static int g_mine[NCELLS];
static int g_rev[NCELLS];
static int g_flag[NCELLS];
static int g_adj[NCELLS];
static int g_q[NCELLS];
static int g_started;
static int g_state;   /* 0=playing, 1=won, 2=lost */
static int g_flags_used;
static int g_rev_count;
static int g_cx;
static int g_cy;
static int g_prev_btn;
static char g_tile_dirty[NCELLS];
static int g_hud_dirty;

static void mines_reset(void) {
    int i;
    for (i = 0; i < NCELLS; i++) {
        g_mine[i] = 0;
        g_rev[i]  = 0;
        g_flag[i] = 0;
        g_adj[i]  = 0;
        g_tile_dirty[i] = 1;
    }
    g_started    = 0;
    g_state      = 0;
    g_flags_used = 0;
    g_rev_count  = 0;
    g_cx         = COLS / 2;
    g_cy         = ROWS / 2;
    g_hud_dirty  = 1;
}

static void mines_place(int safe_x, int safe_y) {
    int placed = 0;
    while (placed < NMINES) {
        int x = rng_mod(COLS);
        int y = rng_mod(ROWS);
        int idx = y * COLS + x;
        int dx = x - safe_x; if (dx < 0) dx = -dx;
        int dy = y - safe_y; if (dy < 0) dy = -dy;
        if (dx <= 1 && dy <= 1) continue;
        if (g_mine[idx]) continue;
        g_mine[idx] = 1;
        placed++;
    }
    int x, y;
    for (y = 0; y < ROWS; y++) {
        for (x = 0; x < COLS; x++) {
            int cnt = 0, dy, dx;
            for (dy = -1; dy <= 1; dy++) {
                for (dx = -1; dx <= 1; dx++) {
                    int nx = x + dx, ny = y + dy;
                    if (nx >= 0 && nx < COLS && ny >= 0 && ny < ROWS) {
                        if (g_mine[ny * COLS + nx]) cnt++;
                    }
                }
            }
            g_adj[y * COLS + x] = cnt;
        }
    }
    g_started = 1;
}

static void mines_reveal(int x, int y) {
    if (g_state != 0 || x < 0 || x >= COLS || y < 0 || y >= ROWS) return;
    int idx = y * COLS + x;
    if (g_rev[idx] || g_flag[idx]) return;
    if (!g_started) mines_place(x, y);

    if (g_mine[idx]) {
        g_rev[idx] = 1;
        g_tile_dirty[idx] = 1;
        g_state = 2;
        g_hud_dirty = 1;
        int i;
        for (i = 0; i < NCELLS; i++) {
            if (g_mine[i]) { g_rev[i] = 1; g_tile_dirty[i] = 1; }
        }
        return;
    }

    int qh = 0, qt = 0;
    g_q[qt++] = idx;
    g_rev[idx] = 1;
    g_tile_dirty[idx] = 1;
    g_rev_count++;

    while (qh < qt) {
        int cur = g_q[qh++];
        if (g_adj[cur] != 0) continue;
        int cx = cur & 15;
        int cy = cur >> 4;
        int dy, dx;
        for (dy = -1; dy <= 1; dy++) {
            for (dx = -1; dx <= 1; dx++) {
                int nx = cx + dx, ny = cy + dy;
                if (nx >= 0 && nx < COLS && ny >= 0 && ny < ROWS) {
                    int ni = ny * COLS + nx;
                    if (!g_rev[ni] && !g_flag[ni] && !g_mine[ni]) {
                        g_rev[ni] = 1;
                        g_tile_dirty[ni] = 1;
                        g_rev_count++;
                        g_q[qt++] = ni;
                    }
                }
            }
        }
    }

    if (g_rev_count >= NCELLS - NMINES) { g_state = 1; g_hud_dirty = 1; }
}

static void mines_toggle_flag(int x, int y) {
    if (g_state != 0 || x < 0 || x >= COLS || y < 0 || y >= ROWS) return;
    int idx = y * COLS + x;
    if (g_rev[idx]) return;
    if (g_flag[idx]) { g_flag[idx] = 0; g_flags_used--; }
    else { g_flag[idx] = 1; g_flags_used++; }
    g_tile_dirty[idx] = 1;
    g_hud_dirty = 1;
}

static int num_color(int n) {
    if (n == 1) return rgb(40, 96, 235);
    if (n == 2) return rgb(28, 148, 52);
    if (n == 3) return rgb(215, 42, 42);
    if (n == 4) return rgb(24, 36, 148);
    if (n == 5) return rgb(148, 28, 28);
    if (n == 6) return rgb(20, 140, 148);
    if (n == 7) return rgb(24, 24, 24);
    return rgb(96, 96, 96);
}

static void mines_draw_tile(int x, int y) {
    int idx = y * COLS + x;
    int px = BOARD_X + x * TILE;
    int py = BOARD_Y + y * TILE;
    if (!g_rev[idx]) {
        gfx_rect(px, py, TILE - 1, TILE - 1, rgb(148, 160, 180));
        gfx_rect(px, py, TILE - 1, 2, rgb(208, 218, 232));
        gfx_rect(px, py, 2, TILE - 1, rgb(208, 218, 232));
        gfx_rect(px, py + TILE - 3, TILE - 1, 2, rgb(84, 96, 116));
        gfx_rect(px + TILE - 3, py, 2, TILE - 1, rgb(84, 96, 116));
        if (g_flag[idx]) {
            gfx_rect(px + 13, py + 6, 2, 16, rgb(28, 28, 28));
            gfx_rect(px + 9, py + 21, 11, 3, rgb(28, 28, 28));
            gfx_rect(px + 15, py + 6, 9, 8, rgb(230, 40, 40));
        }
    } else {
        int rbg = g_mine[idx] ? rgb(210, 56, 56) : rgb(210, 216, 226);
        gfx_rect(px, py, TILE - 1, TILE - 1, rbg);
        gfx_box(px, py, TILE - 1, TILE - 1, rgb(140, 148, 162));
        if (g_mine[idx]) {
            gfx_rect(px + 8, py + 8, 13, 13, rgb(20, 20, 20));
            gfx_rect(px + 13, py + 5, 3, 19, rgb(20, 20, 20));
            gfx_rect(px + 5, py + 13, 19, 3, rgb(20, 20, 20));
            gfx_rect(px + 10, py + 10, 4, 4, rgb(255, 255, 255));
        } else if (g_adj[idx] > 0) {
            gfx_char(px + 11, py + 11, '0' + g_adj[idx], num_color(g_adj[idx]), rbg);
        }
    }
    if (x == g_cx && y == g_cy) {
        gfx_box(px + 1, py + 1, TILE - 3, TILE - 3, rgb(255, 224, 64));
    }
    g_tile_dirty[idx] = 0;
}

static void mines_draw_hud(int full) {
    int c_hud = rgb(30, 44, 68);
    int c_wht = rgb(255, 255, 255);
    if (full) {
        gfx_rect(0, 0, W_SCR, HUD_H, c_hud);
        gfx_text(12, 13, "MINESWEEPER", rgb(255, 210, 96), c_hud);
        gfx_text(132, 13, "MINES:", c_wht, c_hud);
        gfx_text(496, 13, "R:Reset Q:Quit", rgb(180, 200, 224), c_hud);
    } else {
        gfx_rect(184, 10, 48, 14, c_hud);
        gfx_rect(252, 10, 232, 14, c_hud);
    }
    gfx_int(184, 13, NMINES - g_flags_used, rgb(255, 110, 110), c_hud);
    if (g_state == 1) gfx_text(252, 13, "YOU WIN! [R]", rgb(110, 255, 130), c_hud);
    else if (g_state == 2) gfx_text(252, 13, "BOOM! [R]", rgb(255, 100, 100), c_hud);
    else gfx_text(252, 13, "LClick:Dig RClick/F:Flag", rgb(180, 204, 230), c_hud);
    g_hud_dirty = 0;
}

static void mines_draw_full(void) {
    int c_bg = rgb(22, 30, 44);
    gfx_clear(c_bg);
    mines_draw_hud(1);
    gfx_rect(BOARD_X - 6, BOARD_Y - 6, COLS * TILE + 12, ROWS * TILE + 12, rgb(70, 84, 106));
    gfx_box(BOARD_X - 6, BOARD_Y - 6, COLS * TILE + 12, ROWS * TILE + 12, rgb(140, 160, 190));
    int x, y;
    for (y = 0; y < ROWS; y++) {
        for (x = 0; x < COLS; x++) mines_draw_tile(x, y);
    }
    gfx_present();
}

static void mines_draw_dirty(void) {
    int any = 0;
    if (g_hud_dirty) { mines_draw_hud(0); any = 1; }
    int i;
    for (i = 0; i < NCELLS; i++) {
        if (g_tile_dirty[i]) {
            mines_draw_tile(i & 15, i >> 4);
            any = 1;
        }
    }
    if (any) gfx_present();
}

int main(void) {
    int demo = 0;
    if (sys_argc() > 1) {
        char *a1 = (char *)sys_argv(1);
        if (a1 && a1[0] == '-' && a1[1] == 'd') demo = 1;
    }

    if (gfx_width() < W_SCR || gfx_height() < H_SCR) gfx_set_mode(W_SCR, H_SCR);
    rng_seed(ticks() ^ 0x41AE5);
    g_prev_btn = 0;
    mines_reset();

    if (demo) {
        mines_reveal(7, 5);
        mines_toggle_flag(2, 2);
        mines_toggle_flag(13, 9);
        mines_draw_full();
        puts("mines: 640x480 demo frame OK\n");
        return 0;
    }

    mines_draw_full();
    int peek_ev = 0;
    while (1) {
        int ev;
        if (peek_ev != 0) { ev = peek_ev; peek_ev = 0; }
        else ev = ps2_wait();
        int et = ev_type(ev);
        if (et == EV_MOUSE_MOVE) {
            while (ps2_count() > 0) {
                int nxt = ps2_pop();
                if (ev_type(nxt) == EV_MOUSE_MOVE) ev = nxt;
                else { peek_ev = nxt; break; }
            }
        }
        int full = 0;
        if (et == EV_QUIT) return 0;
        if (et == EV_MOUSE_MOVE || et == EV_MOUSE_DOWN || et == EV_MOUSE_RCLICK) {
            int mx = ev_mx(ev);
            int my = ev_my(ev);
            if (mx >= BOARD_X && mx < BOARD_X + COLS * TILE &&
                my >= BOARD_Y && my < BOARD_Y + ROWS * TILE) {
                int gx = sdiv(mx - BOARD_X, TILE);
                int gy = sdiv(my - BOARD_Y, TILE);
                if (gx != g_cx || gy != g_cy) {
                    g_tile_dirty[g_cy * COLS + g_cx] = 1;
                    g_cx = gx; g_cy = gy;
                    g_tile_dirty[g_cy * COLS + g_cx] = 1;
                }
                if (et == EV_MOUSE_DOWN) mines_reveal(gx, gy);
                else if (et == EV_MOUSE_RCLICK) mines_toggle_flag(gx, gy);
            }
        } else if (et == EV_KEY_DOWN) {
            int k = ev_key(ev);
            int old_idx = g_cy * COLS + g_cx;
            if (k == 'q' || k == 'Q' || k == KEY_ESC) return 0;
            if (k == 'r' || k == 'R') { mines_reset(); full = 1; }
            else if (k == KEY_LEFT  || k == 'a' || k == 'A') { if (g_cx > 0) { g_tile_dirty[old_idx] = 1; g_cx--; g_tile_dirty[g_cy * COLS + g_cx] = 1; } }
            else if (k == KEY_RIGHT || k == 'd' || k == 'D') { if (g_cx < COLS - 1) { g_tile_dirty[old_idx] = 1; g_cx++; g_tile_dirty[g_cy * COLS + g_cx] = 1; } }
            else if (k == KEY_UP    || k == 'w' || k == 'W') { if (g_cy > 0) { g_tile_dirty[old_idx] = 1; g_cy--; g_tile_dirty[g_cy * COLS + g_cx] = 1; } }
            else if (k == KEY_DOWN  || k == 's' || k == 'S') { if (g_cy < ROWS - 1) { g_tile_dirty[old_idx] = 1; g_cy++; g_tile_dirty[g_cy * COLS + g_cx] = 1; } }
            else if (k == ' ' || k == 10 || k == 13) mines_reveal(g_cx, g_cy);
            else if (k == 'f' || k == 'F') mines_toggle_flag(g_cx, g_cy);
        }
        if (full) mines_draw_full();
        else mines_draw_dirty();
    }
    return 0;
}
