/* ============================================================================
 * MAYNIX Klondike Solitaire (`apps/solitaire.c` -> `/bin/solitaire`)
 *   Controls: Mouse Click to Draw / Select / Move,
 *             D = Draw, A = Auto-Foundation, R = New Deal, Q / ESC = Quit
 * ============================================================================ */

#include "../include/libc/gfx.h"

#define W_SCR   640
#define H_SCR   480
#define HUD_H   28

#define CARD_W  68
#define CARD_H  92
#define COL_GAP 16
#define LEFT_X  26
#define TOP_Y   42
#define TAB_Y   152

/* Card encoding: bits 0..3 = rank (1..13), bits 4..5 = suit (0=S,1=H,2=D,3=C), bit 6 = face-up */
static int card_rank(int c) { return c & 15; }
static int card_suit(int c) { return (c >> 4) & 3; }
static int card_red(int c)  { int s = card_suit(c); return (s == 1 || s == 2); }
static int card_up(int c)   { return (c >> 6) & 1; }
static int card_flip(int c) { return c | 64; }

static int g_deck[52];
static int g_stock[24];
static int g_stock_n;
static int g_waste[24];
static int g_waste_n;
static int g_fnd[4 * 13];
static int g_fnd_n[4];
static int g_tab[7 * 20];
static int g_tab_n[7];

/* Selection: g_sel_kind: 0=none, 1=waste, 2=tableau (g_sel_col, g_sel_idx) */
static int g_sel_kind;
static int g_sel_col;
static int g_sel_idx;
static int g_moves;
static int g_won;
static int g_prev_btn;

static int  g_dirty_full;
static int  g_dirty_hud;
static int  g_dirty_stock;
static int  g_dirty_waste;
static char g_dirty_fnd[4];
static char g_dirty_tab[7];

static void sol_clear_dirty(void) {
    int i;
    g_dirty_full = 0;
    g_dirty_hud = 0;
    g_dirty_stock = 0;
    g_dirty_waste = 0;
    for (i = 0; i < 4; i++) g_dirty_fnd[i] = 0;
    for (i = 0; i < 7; i++) g_dirty_tab[i] = 0;
}

static void sol_mark_sel_dirty(void) {
    if (g_sel_kind == 1) g_dirty_waste = 1;
    else if (g_sel_kind == 2 && g_sel_col >= 0 && g_sel_col < 7) g_dirty_tab[g_sel_col] = 1;
}

static void sol_deal(void) {
    int i;
    for (i = 0; i < 52; i++) {
        int s = sdiv(i, 13);
        int r = smod(i, 13) + 1;
        g_deck[i] = (s << 4) | r;
    }
    /* Fisher-Yates shuffle */
    for (i = 51; i > 0; i--) {
        int j = rng_mod(i + 1);
        int t = g_deck[i]; g_deck[i] = g_deck[j]; g_deck[j] = t;
    }

    int dp = 0, c, k;
    for (c = 0; c < 4; c++) g_fnd_n[c] = 0;
    for (c = 0; c < 7; c++) {
        g_tab_n[c] = c + 1;
        for (k = 0; k <= c; k++) {
            int card = g_deck[dp++];
            if (k == c) card = card_flip(card);
            g_tab[c * 20 + k] = card;
        }
    }
    g_stock_n = 0;
    while (dp < 52) g_stock[g_stock_n++] = g_deck[dp++];
    g_waste_n  = 0;
    g_sel_kind = 0;
    g_moves    = 0;
    g_won      = 0;
    sol_clear_dirty();
    g_dirty_full = 1;
}

static void sol_check_win(void) {
    int tot = g_fnd_n[0] + g_fnd_n[1] + g_fnd_n[2] + g_fnd_n[3];
    if (tot >= 52) { g_won = 1; g_dirty_full = 1; }
}

static void sol_draw_stock(void) {
    sol_mark_sel_dirty();
    g_sel_kind = 0;
    if (g_stock_n > 0) {
        int card = card_flip(g_stock[--g_stock_n]);
        g_waste[g_waste_n++] = card;
        g_moves++;
        g_dirty_stock = 1; g_dirty_waste = 1; g_dirty_hud = 1;
    } else if (g_waste_n > 0) {
        while (g_waste_n > 0) {
            g_stock[g_stock_n++] = g_waste[--g_waste_n] & 63;
        }
        g_moves++;
        g_dirty_stock = 1; g_dirty_waste = 1; g_dirty_hud = 1;
    }
}

static int sol_can_fnd(int card, int f) {
    int n = g_fnd_n[f];
    if (n == 0) return card_rank(card) == 1;
    int top = g_fnd[f * 13 + n - 1];
    return (card_suit(card) == card_suit(top)) && (card_rank(card) == card_rank(top) + 1);
}

static int sol_can_tab(int card, int col) {
    int n = g_tab_n[col];
    if (n == 0) return card_rank(card) == 13;
    int top = g_tab[col * 20 + n - 1];
    if (!card_up(top)) return 0;
    return (card_red(card) != card_red(top)) && (card_rank(card) == card_rank(top) - 1);
}

static void sol_flip_top(int col) {
    int n = g_tab_n[col];
    if (n > 0 && !card_up(g_tab[col * 20 + n - 1])) {
        g_tab[col * 20 + n - 1] = card_flip(g_tab[col * 20 + n - 1]);
    }
}

static int sol_try_move_to_fnd(int f) {
    if (g_sel_kind == 1 && g_waste_n > 0) {
        int card = g_waste[g_waste_n - 1];
        if (sol_can_fnd(card, f)) {
            g_fnd[f * 13 + g_fnd_n[f]++] = card;
            g_waste_n--;
            g_sel_kind = 0;
            g_moves++;
            g_dirty_waste = 1; g_dirty_fnd[f] = 1; g_dirty_hud = 1;
            sol_check_win();
            return 1;
        }
    } else if (g_sel_kind == 2) {
        int c = g_sel_col;
        if (g_sel_idx == g_tab_n[c] - 1 && g_tab_n[c] > 0) {
            int card = g_tab[c * 20 + g_tab_n[c] - 1];
            if (sol_can_fnd(card, f)) {
                g_fnd[f * 13 + g_fnd_n[f]++] = card;
                g_tab_n[c]--;
                sol_flip_top(c);
                g_sel_kind = 0;
                g_moves++;
                g_dirty_tab[c] = 1; g_dirty_fnd[f] = 1; g_dirty_hud = 1;
                sol_check_win();
                return 1;
            }
        }
    }
    return 0;
}

static int sol_try_move_to_tab(int dst) {
    if (g_sel_kind == 1 && g_waste_n > 0) {
        int card = g_waste[g_waste_n - 1];
        if (sol_can_tab(card, dst) && g_tab_n[dst] < 20) {
            g_tab[dst * 20 + g_tab_n[dst]++] = card;
            g_waste_n--;
            g_sel_kind = 0;
            g_moves++;
            g_dirty_waste = 1; g_dirty_tab[dst] = 1; g_dirty_hud = 1;
            return 1;
        }
    } else if (g_sel_kind == 2) {
        int src = g_sel_col;
        if (src == dst) { g_sel_kind = 0; g_dirty_tab[src] = 1; return 0; }
        int cnt = g_tab_n[src] - g_sel_idx;
        if (cnt <= 0 || g_tab_n[dst] + cnt > 20) return 0;
        int lead = g_tab[src * 20 + g_sel_idx];
        if (sol_can_tab(lead, dst)) {
            int k;
            for (k = 0; k < cnt; k++) {
                g_tab[dst * 20 + g_tab_n[dst]++] = g_tab[src * 20 + g_sel_idx + k];
            }
            g_tab_n[src] -= cnt;
            sol_flip_top(src);
            g_sel_kind = 0;
            g_moves++;
            g_dirty_tab[src] = 1; g_dirty_tab[dst] = 1; g_dirty_hud = 1;
            return 1;
        }
    }
    return 0;
}

static void sol_auto_fnd(void) {
    int f;
    if (g_sel_kind != 0) {
        for (f = 0; f < 4; f++) if (sol_try_move_to_fnd(f)) return;
    }
    /* Try waste top */
    if (g_waste_n > 0) {
        int card = g_waste[g_waste_n - 1];
        for (f = 0; f < 4; f++) {
            if (sol_can_fnd(card, f)) {
                g_fnd[f * 13 + g_fnd_n[f]++] = card;
                g_waste_n--;
                g_moves++;
                g_dirty_waste = 1; g_dirty_fnd[f] = 1; g_dirty_hud = 1;
                sol_check_win();
                return;
            }
        }
    }
    /* Try each tableau top */
    int c;
    for (c = 0; c < 7; c++) {
        if (g_tab_n[c] > 0) {
            int card = g_tab[c * 20 + g_tab_n[c] - 1];
            for (f = 0; f < 4; f++) {
                if (sol_can_fnd(card, f)) {
                    g_fnd[f * 13 + g_fnd_n[f]++] = card;
                    g_tab_n[c]--;
                    sol_flip_top(c);
                    g_moves++;
                    g_dirty_tab[c] = 1; g_dirty_fnd[f] = 1; g_dirty_hud = 1;
                    sol_check_win();
                    return;
                }
            }
        }
    }
}

static void draw_card(int x, int y, int card, int selected) {
    int c_wht = rgb(248, 248, 250);
    int c_brd = selected ? rgb(255, 224, 48) : rgb(32, 42, 56);
    if (!card_up(card)) {
        gfx_rect(x, y, CARD_W, CARD_H, rgb(36, 78, 160));
        gfx_rect(x + 5, y + 5, CARD_W - 10, CARD_H - 10, rgb(56, 108, 196));
        gfx_box(x + 5, y + 5, CARD_W - 10, CARD_H - 10, rgb(180, 210, 250));
        gfx_box(x, y, CARD_W, CARD_H, c_brd);
        return;
    }
    gfx_rect(x, y, CARD_W, CARD_H, c_wht);
    gfx_box(x, y, CARD_W, CARD_H, c_brd);
    if (selected) gfx_box(x + 1, y + 1, CARD_W - 2, CARD_H - 2, rgb(255, 224, 48));

    int r = card_rank(card);
    int s = card_suit(card);
    int col = card_red(card) ? rgb(212, 32, 44) : rgb(22, 26, 36);

    char rstr[3];
    if (r == 1)       { rstr[0] = 'A'; rstr[1] = 0; }
    else if (r == 10) { rstr[0] = '1'; rstr[1] = '0'; rstr[2] = 0; }
    else if (r == 11) { rstr[0] = 'J'; rstr[1] = 0; }
    else if (r == 12) { rstr[0] = 'Q'; rstr[1] = 0; }
    else if (r == 13) { rstr[0] = 'K'; rstr[1] = 0; }
    else              { rstr[0] = '0' + r; rstr[1] = 0; }

    char sc = 'S';
    if (s == 1) sc = 'H';
    else if (s == 2) sc = 'D';
    else if (s == 3) sc = 'C';

    gfx_text(x + 5, y + 5, rstr, col, c_wht);
    gfx_char(x + CARD_W - 13, y + 5, sc, col, c_wht);

    /* Center pip emblem */
    int mx = x + CARD_W / 2 - 8;
    int my = y + CARD_H / 2 - 8;
    if (s == 1) {
        /* Heart */
        gfx_rect(mx + 2, my + 2, 5, 5, col);
        gfx_rect(mx + 9, my + 2, 5, 5, col);
        gfx_rect(mx + 2, my + 6, 12, 5, col);
        gfx_rect(mx + 5, my + 11, 6, 4, col);
    } else if (s == 2) {
        /* Diamond */
        gfx_rect(mx + 6, my + 1, 4, 14, col);
        gfx_rect(mx + 3, my + 4, 10, 8, col);
        gfx_rect(mx + 1, my + 6, 14, 4, col);
    } else if (s == 0) {
        /* Spade */
        gfx_rect(mx + 6, my + 1, 4, 11, col);
        gfx_rect(mx + 2, my + 5, 12, 6, col);
        gfx_rect(mx + 4, my + 12, 8, 3, col);
    } else {
        /* Club */
        gfx_rect(mx + 5, my + 1, 6, 6, col);
        gfx_rect(mx + 1, my + 6, 6, 6, col);
        gfx_rect(mx + 9, my + 6, 6, 6, col);
        gfx_rect(mx + 6, my + 10, 4, 5, col);
    }
    gfx_text(x + CARD_W - 20, y + CARD_H - 13, rstr, col, c_wht);
}

static void draw_slot(int x, int y, const char *lbl) {
    gfx_rect(x, y, CARD_W, CARD_H, rgb(18, 92, 48));
    gfx_box(x, y, CARD_W, CARD_H, rgb(64, 152, 92));
    if (lbl) gfx_text(x + 14, y + 40, lbl, rgb(130, 200, 150), rgb(18, 92, 48));
}

static void sol_draw_hud(int full) {
    int c_hud = rgb(18, 44, 34);
    int c_wht = rgb(255, 255, 255);
    if (full) {
        gfx_rect(0, 0, W_SCR, HUD_H, c_hud);
        gfx_text(12, 10, "KLONDIKE SOLITAIRE", rgb(255, 224, 96), c_hud);
        gfx_text(182, 10, "MOVES:", c_wht, c_hud);
        gfx_text(300, 10, "Click/D:Draw A:Auto R:Deal Q:Quit", rgb(186, 220, 198), c_hud);
    } else {
        gfx_rect(236, 8, 56, 12, c_hud);
    }
    gfx_int(236, 10, g_moves, rgb(120, 255, 140), c_hud);
    g_dirty_hud = 0;
}

static void sol_draw_stock_slot(void) {
    int sx = LEFT_X;
    if (g_stock_n > 0) draw_card(sx, TOP_Y, g_stock[g_stock_n - 1] & 63, 0);
    else draw_slot(sx, TOP_Y, "DEAL");
    g_dirty_stock = 0;
}

static void sol_draw_waste_slot(void) {
    int wx = LEFT_X + (CARD_W + COL_GAP);
    if (g_waste_n > 0) draw_card(wx, TOP_Y, g_waste[g_waste_n - 1], g_sel_kind == 1);
    else draw_slot(wx, TOP_Y, "WST");
    g_dirty_waste = 0;
}

static void sol_draw_fnd(int f) {
    int fx = LEFT_X + (3 + f) * (CARD_W + COL_GAP);
    if (g_fnd_n[f] > 0) draw_card(fx, TOP_Y, g_fnd[f * 13 + g_fnd_n[f] - 1], 0);
    else draw_slot(fx, TOP_Y, "ACE");
    g_dirty_fnd[f] = 0;
}

static void sol_draw_tab(int c, int erase) {
    int tx = LEFT_X + c * (CARD_W + COL_GAP);
    if (erase) gfx_rect(tx, TAB_Y, CARD_W, H_SCR - TAB_Y, rgb(22, 110, 58));
    int n = g_tab_n[c];
    if (n == 0) {
        draw_slot(tx, TAB_Y, "K");
    } else {
        int step = (n > 10) ? 16 : 20;
        int k;
        for (k = 0; k < n; k++) {
            int sel = (g_sel_kind == 2 && g_sel_col == c && k >= g_sel_idx);
            draw_card(tx, TAB_Y + k * step, g_tab[c * 20 + k], sel);
        }
    }
    g_dirty_tab[c] = 0;
}

static void sol_draw_full(void) {
    int c_felt = rgb(22, 110, 58);
    int c_wht  = rgb(255, 255, 255);

    gfx_clear(c_felt);
    sol_draw_hud(1);
    sol_draw_stock_slot();
    sol_draw_waste_slot();
    int f, c;
    for (f = 0; f < 4; f++) sol_draw_fnd(f);
    for (c = 0; c < 7; c++) sol_draw_tab(c, 0);

    if (g_won) {
        gfx_rect(180, 200, 280, 72, rgb(18, 44, 34));
        gfx_box(180, 200, 280, 72, rgb(255, 224, 80));
        gfx_text(254, 218, "YOU WON SOLITAIRE!", rgb(120, 255, 140), rgb(18, 44, 34));
        gfx_text(216, 244, "R:New Deal    Q:Quit", c_wht, rgb(18, 44, 34));
    }

    sol_clear_dirty();
    gfx_present();
}

static void sol_draw_dirty(void) {
    if (g_dirty_full) { sol_draw_full(); return; }
    int any = 0, i;
    if (g_dirty_hud)   { sol_draw_hud(0); any = 1; }
    if (g_dirty_stock) { sol_draw_stock_slot(); any = 1; }
    if (g_dirty_waste) { sol_draw_waste_slot(); any = 1; }
    for (i = 0; i < 4; i++) if (g_dirty_fnd[i]) { sol_draw_fnd(i); any = 1; }
    for (i = 0; i < 7; i++) if (g_dirty_tab[i]) { sol_draw_tab(i, 1); any = 1; }
    if (any) gfx_present();
}

static void sol_handle_click(int mx, int my) {
    /* Top row: Stock, Waste, Foundations */
    if (my >= TOP_Y && my < TOP_Y + CARD_H) {
        int sx = LEFT_X;
        int wx = LEFT_X + (CARD_W + COL_GAP);
        if (mx >= sx && mx < sx + CARD_W) { sol_draw_stock(); return; }
        if (mx >= wx && mx < wx + CARD_W) {
            if (g_waste_n > 0) {
                if (g_sel_kind == 1) {
                    int f;
                    for (f = 0; f < 4; f++) if (sol_try_move_to_fnd(f)) return;
                    g_sel_kind = 0;
                    g_dirty_waste = 1;
                } else {
                    sol_mark_sel_dirty();
                    g_sel_kind = 1;
                    g_dirty_waste = 1;
                }
            }
            return;
        }
        int f;
        for (f = 0; f < 4; f++) {
            int fx = LEFT_X + (3 + f) * (CARD_W + COL_GAP);
            if (mx >= fx && mx < fx + CARD_W) {
                sol_try_move_to_fnd(f);
                return;
            }
        }
    }

    /* Tableau columns */
    if (my >= TAB_Y) {
        int c;
        for (c = 0; c < 7; c++) {
            int tx = LEFT_X + c * (CARD_W + COL_GAP);
            if (mx < tx || mx >= tx + CARD_W) continue;
            if (g_sel_kind != 0) {
                if (sol_try_move_to_tab(c)) return;
            }
            int n = g_tab_n[c];
            if (n == 0) { sol_mark_sel_dirty(); g_sel_kind = 0; return; }
            int step = (n > 10) ? 16 : 20;
            int idx = sdiv(my - TAB_Y, step);
            if (idx >= n) idx = n - 1;
            if (idx >= 0 && card_up(g_tab[c * 20 + idx])) {
                if (g_sel_kind == 2 && g_sel_col == c && g_sel_idx == idx) {
                    int f;
                    for (f = 0; f < 4; f++) if (sol_try_move_to_fnd(f)) return;
                    g_sel_kind = 0;
                    g_dirty_tab[c] = 1;
                } else {
                    sol_mark_sel_dirty();
                    g_sel_kind = 2;
                    g_sel_col  = c;
                    g_sel_idx  = idx;
                    g_dirty_tab[c] = 1;
                }
            } else {
                sol_mark_sel_dirty();
                g_sel_kind = 0;
            }
            return;
        }
    }
    if (g_sel_kind != 0) {
        sol_mark_sel_dirty();
        g_sel_kind = 0;
    }
}

int main(void) {
    int demo = 0;
    if (sys_argc() > 1) {
        char *a1 = (char *)sys_argv(1);
        if (a1 && a1[0] == '-' && a1[1] == 'd') demo = 1;
    }

    if (gfx_width() < W_SCR || gfx_height() < H_SCR) gfx_set_mode(W_SCR, H_SCR);
    rng_seed(ticks() ^ 0x50117);
    g_prev_btn = 0;
    sol_deal();

    if (demo) {
        sol_draw_stock();
        sol_draw_full();
        puts("solitaire: 640x480 demo frame OK\n");
        return 0;
    }

    sol_draw_full();
    while (1) {
        int ev = ps2_wait();
        int et = ev_type(ev);
        if (et == EV_QUIT) return 0;
        if (et == EV_MOUSE_DOWN) {
            sol_handle_click(ev_mx(ev), ev_my(ev));
        } else if (et == EV_MOUSE_RCLICK) {
            sol_auto_fnd();
        } else if (et == EV_KEY_DOWN) {
            int k = ev_key(ev);
            if (k == 'q' || k == 'Q' || k == KEY_ESC) return 0;
            if (k == 'r' || k == 'R') { sol_deal(); }
            else if (k == 'd' || k == 'D' || k == ' ') { sol_draw_stock(); }
            else if (k == 'a' || k == 'A') { sol_auto_fnd(); }
        }
        sol_draw_dirty();
    }
    return 0;
}
