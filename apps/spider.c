/* ============================================================================
 * MAYNIX 4-Suit Spider Solitaire with Multi-Step Undo (`apps/spider.c`)
 *   - 2 full 52-card decks (104 cards, all 4 suits: S, H, D, C)
 *   - 10 Tableau columns + 50-card Stock (5 deals of 10) + 8 Completed Runs
 *   - Full 32-step Undo stack (reverses moves, flips, stock deals, & K->A clears)
 *   Controls: Click = Select/Move/Deal, U/Z/RClick = Undo, D = Deal, R = New, Q/ESC = Quit
 * ============================================================================ */

#include "../include/libc/gfx.h"

#define W_SCR    640
#define H_SCR    480
#define HUD_H    30

#define NCOLS    10
#define MAX_COL  26
#define CARD_W   58
#define CARD_H   76
#define COL_GAP  4
#define LEFT_X   12
#define TOP_Y    38
#define TAB_Y    124

#define UNDO_MAX 32

/* Card encoding: bits 0..3 = rank (1..13), bits 4..5 = suit (0=S,1=H,2=D,3=C), bit 6 = face-up */
static int c_rank(int c) { return c & 15; }
static int c_suit(int c) { return (c >> 4) & 3; }
static int c_red(int c)  { int s = c_suit(c); return (s == 1 || s == 2); }
static int c_up(int c)   { return (c >> 6) & 1; }
static int c_flip(int c) { return c | 64; }
static int c_down(int c) { return c & 63; }

static int g_deck[104];
static int g_tab[NCOLS * MAX_COL];
static int g_tab_n[NCOLS];
static int g_stock[50];
static int g_stock_n;
static int g_done_suits[8];
static int g_done_n;

static int g_sel_col; /* -1 = none */
static int g_sel_idx;
static int g_moves;
static int g_score;
static int g_won;

static int  g_dirty_full;
static int  g_dirty_hud;
static int  g_dirty_top;
static char g_dirty_col[NCOLS];

static void sp_clear_dirty(void) {
    int i;
    g_dirty_full = 0;
    g_dirty_hud = 0;
    g_dirty_top = 0;
    for (i = 0; i < NCOLS; i++) g_dirty_col[i] = 0;
}

/* Multi-step Undo Stack (32 moves) */
static int u_kind[UNDO_MAX];     /* 0=move, 1=deal10 */
static int u_src[UNDO_MAX];
static int u_dst[UNDO_MAX];
static int u_cnt[UNDO_MAX];
static int u_flip_s[UNDO_MAX];
static int u_comp_col[UNDO_MAX]; /* -1 or col that completed K->A */
static int u_comp_suit[UNDO_MAX];
static int u_comp_flip[UNDO_MAX];
static int u_top;

static void undo_push(int kind, int src, int dst, int cnt, int flip_s,
                      int comp_col, int comp_suit, int comp_flip) {
    if (u_top >= UNDO_MAX) {
        int i;
        for (i = 0; i < UNDO_MAX - 1; i++) {
            u_kind[i]      = u_kind[i + 1];
            u_src[i]       = u_src[i + 1];
            u_dst[i]       = u_dst[i + 1];
            u_cnt[i]       = u_cnt[i + 1];
            u_flip_s[i]    = u_flip_s[i + 1];
            u_comp_col[i]  = u_comp_col[i + 1];
            u_comp_suit[i] = u_comp_suit[i + 1];
            u_comp_flip[i] = u_comp_flip[i + 1];
        }
        u_top = UNDO_MAX - 1;
    }
    u_kind[u_top]      = kind;
    u_src[u_top]       = src;
    u_dst[u_top]       = dst;
    u_cnt[u_top]       = cnt;
    u_flip_s[u_top]    = flip_s;
    u_comp_col[u_top]  = comp_col;
    u_comp_suit[u_top] = comp_suit;
    u_comp_flip[u_top] = comp_flip;
    u_top++;
}

static void sp_deal_new(void) {
    int i;
    for (i = 0; i < 104; i++) {
        int k = smod(i, 52);
        int s = sdiv(k, 13);
        int r = smod(k, 13) + 1;
        g_deck[i] = (s << 4) | r;
    }
    for (i = 103; i > 0; i--) {
        int j = rng_mod(i + 1);
        int t = g_deck[i]; g_deck[i] = g_deck[j]; g_deck[j] = t;
    }

    int dp = 0, c, k;
    for (c = 0; c < NCOLS; c++) {
        int cnt = (c < 4) ? 6 : 5;
        g_tab_n[c] = cnt;
        for (k = 0; k < cnt; k++) {
            int card = g_deck[dp++];
            if (k == cnt - 1) card = c_flip(card);
            g_tab[c * MAX_COL + k] = card;
        }
    }
    g_stock_n = 0;
    while (dp < 104) g_stock[g_stock_n++] = g_deck[dp++];
    g_done_n  = 0;
    g_sel_col = -1;
    g_sel_idx = 0;
    g_moves   = 0;
    g_score   = 500;
    g_won     = 0;
    u_top     = 0;
    sp_clear_dirty();
    g_dirty_full = 1;
}

static int sp_is_valid_run(int col, int idx) {
    int n = g_tab_n[col];
    if (idx < 0 || idx >= n) return 0;
    if (!c_up(g_tab[col * MAX_COL + idx])) return 0;
    int s = c_suit(g_tab[col * MAX_COL + idx]);
    int r = c_rank(g_tab[col * MAX_COL + idx]);
    int k;
    for (k = idx + 1; k < n; k++) {
        int card = g_tab[col * MAX_COL + k];
        if (!c_up(card) || c_suit(card) != s || c_rank(card) != r - 1) return 0;
        r--;
    }
    return 1;
}

/* Check if col ends with a face-up same-suit K..A run; if so clear it and return suit */
static int sp_check_complete(int col, int *out_flipped) {
    *out_flipped = 0;
    int n = g_tab_n[col];
    if (n < 13) return -1;
    int start = n - 13;
    int first = g_tab[col * MAX_COL + start];
    if (!c_up(first) || c_rank(first) != 13) return -1;
    int suit = c_suit(first);
    int k;
    for (k = 0; k < 13; k++) {
        int card = g_tab[col * MAX_COL + start + k];
        if (!c_up(card) || c_suit(card) != suit || c_rank(card) != 13 - k) return -1;
    }
    g_tab_n[col] -= 13;
    if (g_tab_n[col] > 0 && !c_up(g_tab[col * MAX_COL + g_tab_n[col] - 1])) {
        g_tab[col * MAX_COL + g_tab_n[col] - 1] = c_flip(g_tab[col * MAX_COL + g_tab_n[col] - 1]);
        *out_flipped = 1;
    }
    if (g_done_n < 8) g_done_suits[g_done_n++] = suit;
    g_score += 100;
    g_dirty_top = 1;
    g_dirty_hud = 1;
    if (g_done_n >= 8) { g_won = 1; g_dirty_full = 1; }
    return suit;
}

static int sp_try_move(int dst) {
    int src = g_sel_col;
    if (src < 0 || src == dst) {
        if (src >= 0) g_dirty_col[src] = 1;
        g_sel_col = -1;
        return 0;
    }
    int cnt = g_tab_n[src] - g_sel_idx;
    if (cnt <= 0 || g_tab_n[dst] + cnt > MAX_COL) return 0;
    int lead = g_tab[src * MAX_COL + g_sel_idx];
    if (g_tab_n[dst] > 0) {
        int top = g_tab[dst * MAX_COL + g_tab_n[dst] - 1];
        if (!c_up(top) || c_rank(top) != c_rank(lead) + 1) return 0;
    }
    int k;
    for (k = 0; k < cnt; k++) {
        g_tab[dst * MAX_COL + g_tab_n[dst]++] = g_tab[src * MAX_COL + g_sel_idx + k];
    }
    g_tab_n[src] -= cnt;
    int flip_s = 0;
    if (g_tab_n[src] > 0 && !c_up(g_tab[src * MAX_COL + g_tab_n[src] - 1])) {
        g_tab[src * MAX_COL + g_tab_n[src] - 1] = c_flip(g_tab[src * MAX_COL + g_tab_n[src] - 1]);
        flip_s = 1;
    }
    int cflip = 0;
    int csuit = sp_check_complete(dst, &cflip);
    undo_push(0, src, dst, cnt, flip_s, (csuit >= 0) ? dst : -1, csuit, cflip);
    g_sel_col = -1;
    g_moves++;
    if (g_score > 0) g_score--;
    g_dirty_col[src] = 1;
    g_dirty_col[dst] = 1;
    g_dirty_hud = 1;
    return 1;
}

static void sp_deal_row(void) {
    if (g_sel_col >= 0) g_dirty_col[g_sel_col] = 1;
    g_sel_col = -1;
    if (g_stock_n < NCOLS) return;
    int c;
    /* Check room in every column */
    for (c = 0; c < NCOLS; c++) {
        if (g_tab_n[c] >= MAX_COL) return;
    }
    int ccol = -1, csuit = -1, cflip = 0;
    for (c = 0; c < NCOLS; c++) {
        int card = c_flip(g_stock[--g_stock_n]);
        g_tab[c * MAX_COL + g_tab_n[c]++] = card;
        g_dirty_col[c] = 1;
        if (ccol < 0) {
            int f = 0;
            int s = sp_check_complete(c, &f);
            if (s >= 0) { ccol = c; csuit = s; cflip = f; }
        }
    }
    undo_push(1, 0, 0, NCOLS, 0, ccol, csuit, cflip);
    g_moves++;
    g_dirty_top = 1;
    g_dirty_hud = 1;
}

static void sp_undo(void) {
    if (u_top <= 0) return;
    int was_won = g_won;
    if (g_sel_col >= 0) g_dirty_col[g_sel_col] = 1;
    u_top--;
    g_sel_col = -1;
    g_won = 0;
    if (was_won) g_dirty_full = 1;

    /* First restore any K->A run that was auto-completed by this action */
    if (u_comp_col[u_top] >= 0 && g_done_n > 0) {
        int cc = u_comp_col[u_top];
        int cs = u_comp_suit[u_top];
        g_done_n--;
        g_score -= 100;
        if (u_comp_flip[u_top] && g_tab_n[cc] > 0) {
            g_tab[cc * MAX_COL + g_tab_n[cc] - 1] = c_down(g_tab[cc * MAX_COL + g_tab_n[cc] - 1]);
        }
        int k;
        for (k = 0; k < 13; k++) {
            g_tab[cc * MAX_COL + g_tab_n[cc]++] = c_flip((cs << 4) | (13 - k));
        }
        g_dirty_col[cc] = 1;
        g_dirty_top = 1;
    }

    if (u_kind[u_top] == 1) {
        /* Reverse deal-10 back into stock in reverse column order */
        int c;
        for (c = NCOLS - 1; c >= 0; c--) {
            if (g_tab_n[c] > 0) {
                int card = c_down(g_tab[c * MAX_COL + --g_tab_n[c]]);
                g_stock[g_stock_n++] = card;
                g_dirty_col[c] = 1;
            }
        }
        g_dirty_top = 1;
    } else {
        int src = u_src[u_top];
        int dst = u_dst[u_top];
        int cnt = u_cnt[u_top];
        if (u_flip_s[u_top] && g_tab_n[src] > 0) {
            g_tab[src * MAX_COL + g_tab_n[src] - 1] = c_down(g_tab[src * MAX_COL + g_tab_n[src] - 1]);
        }
        int start = g_tab_n[dst] - cnt;
        int k;
        for (k = 0; k < cnt; k++) {
            g_tab[src * MAX_COL + g_tab_n[src]++] = g_tab[dst * MAX_COL + start + k];
        }
        g_tab_n[dst] -= cnt;
        g_dirty_col[src] = 1;
        g_dirty_col[dst] = 1;
        g_score++;
    }
    if (g_moves > 0) g_moves--;
    g_dirty_hud = 1;
}

static void draw_pip(int mx, int my, int s, int col) {
    if (s == 1) {
        gfx_rect(mx + 1, my + 2, 4, 4, col);
        gfx_rect(mx + 7, my + 2, 4, 4, col);
        gfx_rect(mx + 1, my + 5, 10, 4, col);
        gfx_rect(mx + 4, my + 9, 4, 3, col);
    } else if (s == 2) {
        gfx_rect(mx + 5, my + 1, 2, 10, col);
        gfx_rect(mx + 3, my + 3, 6, 6, col);
        gfx_rect(mx + 1, my + 5, 10, 2, col);
    } else if (s == 0) {
        gfx_rect(mx + 5, my + 1, 2, 9, col);
        gfx_rect(mx + 2, my + 4, 8, 5, col);
        gfx_rect(mx + 3, my + 10, 6, 2, col);
    } else {
        gfx_rect(mx + 4, my + 1, 4, 4, col);
        gfx_rect(mx + 1, my + 5, 4, 4, col);
        gfx_rect(mx + 7, my + 5, 4, 4, col);
        gfx_rect(mx + 5, my + 8, 2, 4, col);
    }
}

static void draw_card(int x, int y, int card, int sel) {
    int c_wht = rgb(248, 248, 250);
    int c_brd = sel ? rgb(255, 224, 48) : rgb(30, 42, 56);
    if (!c_up(card)) {
        gfx_rect(x, y, CARD_W, CARD_H, rgb(34, 72, 148));
        gfx_rect(x + 4, y + 4, CARD_W - 8, CARD_H - 8, rgb(52, 98, 184));
        gfx_box(x + 4, y + 4, CARD_W - 8, CARD_H - 8, rgb(170, 200, 245));
        gfx_box(x, y, CARD_W, CARD_H, c_brd);
        return;
    }
    gfx_rect(x, y, CARD_W, CARD_H, c_wht);
    gfx_box(x, y, CARD_W, CARD_H, c_brd);
    if (sel) gfx_box(x + 1, y + 1, CARD_W - 2, CARD_H - 2, rgb(255, 224, 48));

    int r = c_rank(card);
    int s = c_suit(card);
    int col = c_red(card) ? rgb(212, 32, 44) : rgb(22, 26, 36);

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

    gfx_text(x + 4, y + 4, rstr, col, c_wht);
    gfx_char(x + CARD_W - 12, y + 4, sc, col, c_wht);
    draw_pip(x + CARD_W / 2 - 6, y + CARD_H / 2 - 4, s, col);
}

static void sp_draw_hud(int full) {
    int c_hud = rgb(16, 40, 32);
    int c_wht = rgb(255, 255, 255);
    if (full) {
        gfx_rect(0, 0, W_SCR, HUD_H, c_hud);
        gfx_text(10, 11, "SPIDER (4-SUIT)", rgb(255, 224, 96), c_hud);
        gfx_text(146, 11, "SCORE:", c_wht, c_hud);
        gfx_text(242, 11, "RUNS:", c_wht, c_hud);
        gfx_text(298, 11, "/8", rgb(180, 210, 195), c_hud);
        gfx_rect(418, 5, 48, 20, rgb(44, 120, 74));
        gfx_box(418, 5, 48, 20, rgb(120, 220, 150));
        gfx_text(426, 11, "DEAL", c_wht, rgb(44, 120, 74));
        gfx_text(476, 11, "U:Undo R:New Q:Quit", rgb(180, 215, 198), c_hud);
    } else {
        gfx_rect(198, 9, 40, 12, c_hud);
        gfx_rect(286, 9, 10, 12, c_hud);
    }
    gfx_int(198, 11, g_score, rgb(120, 255, 140), c_hud);
    gfx_int(286, 11, g_done_n, rgb(255, 210, 100), c_hud);
    int ub = (u_top > 0) ? rgb(52, 108, 178) : rgb(44, 58, 68);
    gfx_rect(334, 5, 76, 20, ub);
    gfx_box(334, 5, 76, 20, rgb(140, 185, 235));
    gfx_text(342, 11, "UNDO", c_wht, ub);
    gfx_int(382, 11, u_top, rgb(255, 224, 96), ub);
    g_dirty_hud = 0;
}

static void sp_draw_top(int erase) {
    if (erase) gfx_rect(LEFT_X, TOP_Y, W_SCR - LEFT_X, CARD_H, rgb(18, 96, 56));
    int deals_left = sdiv(g_stock_n, NCOLS);
    int d;
    if (deals_left == 0) {
        gfx_rect(LEFT_X, TOP_Y, CARD_W, CARD_H, rgb(14, 78, 44));
        gfx_box(LEFT_X, TOP_Y, CARD_W, CARD_H, rgb(60, 140, 88));
        gfx_text(LEFT_X + 10, TOP_Y + 34, "EMPTY", rgb(110, 170, 130), rgb(14, 78, 44));
    } else {
        for (d = 0; d < deals_left; d++) {
            draw_card(LEFT_X + d * 12, TOP_Y, 0, 0);
        }
    }
    int r;
    for (r = 0; r < 8; r++) {
        int rx = 186 + r * 54;
        if (r < g_done_n) {
            int card = c_flip((g_done_suits[r] << 4) | 13);
            draw_card(rx, TOP_Y, card, 0);
        } else {
            gfx_rect(rx, TOP_Y, 48, CARD_H, rgb(14, 78, 44));
            gfx_box(rx, TOP_Y, 48, CARD_H, rgb(56, 132, 82));
        }
    }
    g_dirty_top = 0;
}

static void sp_draw_col(int c, int erase) {
    int tx = LEFT_X + c * (CARD_W + COL_GAP);
    if (erase) gfx_rect(tx, TAB_Y, CARD_W, H_SCR - TAB_Y, rgb(18, 96, 56));
    int n = g_tab_n[c];
    if (n == 0) {
        gfx_rect(tx, TAB_Y, CARD_W, CARD_H, rgb(14, 78, 44));
        gfx_box(tx, TAB_Y, CARD_W, CARD_H, rgb(60, 140, 88));
    } else {
        int step = (n > 14) ? 12 : ((n > 10) ? 15 : 18);
        int cy = TAB_Y;
        int k;
        for (k = 0; k < n; k++) {
            int card = g_tab[c * MAX_COL + k];
            int sel = (g_sel_col == c && k >= g_sel_idx);
            draw_card(tx, cy, card, sel);
            cy += c_up(card) ? step : 9;
        }
    }
    g_dirty_col[c] = 0;
}

static void sp_draw_full(void) {
    int c_felt = rgb(18, 96, 56);
    int c_wht  = rgb(255, 255, 255);
    gfx_clear(c_felt);
    sp_draw_hud(1);
    sp_draw_top(0);
    int c;
    for (c = 0; c < NCOLS; c++) sp_draw_col(c, 0);
    if (g_won) {
        gfx_rect(175, 195, 290, 74, rgb(16, 40, 32));
        gfx_box(175, 195, 290, 74, rgb(255, 224, 80));
        gfx_text(226, 212, "SPIDER SOLITAIRE WON!", rgb(120, 255, 140), rgb(16, 40, 32));
        gfx_text(220, 238, "R:New Deal    Q:Quit", c_wht, rgb(16, 40, 32));
    }
    sp_clear_dirty();
    gfx_present();
}

static void sp_draw_dirty(void) {
    if (g_dirty_full) { sp_draw_full(); return; }
    int any = 0, c;
    if (g_dirty_hud) { sp_draw_hud(0); any = 1; }
    if (g_dirty_top) { sp_draw_top(1); any = 1; }
    for (c = 0; c < NCOLS; c++) {
        if (g_dirty_col[c]) { sp_draw_col(c, 1); any = 1; }
    }
    if (any) gfx_present();
}

static void sp_handle_click(int mx, int my) {
    /* HUD buttons */
    if (my < HUD_H) {
        if (mx >= 334 && mx < 410) { sp_undo(); return; }
        if (mx >= 418 && mx < 466) { sp_deal_row(); return; }
        return;
    }
    /* Stock pile click */
    if (my >= TOP_Y && my < TOP_Y + CARD_H && mx >= LEFT_X && mx < LEFT_X + 120) {
        sp_deal_row();
        return;
    }
    /* Tableau column click */
    if (my >= TAB_Y) {
        int c;
        for (c = 0; c < NCOLS; c++) {
            int tx = LEFT_X + c * (CARD_W + COL_GAP);
            if (mx < tx || mx >= tx + CARD_W) continue;
            if (g_sel_col >= 0) {
                if (sp_try_move(c)) return;
            }
            int n = g_tab_n[c];
            if (n == 0) {
                if (g_sel_col >= 0) g_dirty_col[g_sel_col] = 1;
                g_sel_col = -1;
                return;
            }
            int step = (n > 14) ? 12 : ((n > 10) ? 15 : 18);
            /* Find clicked card index from bottom up */
            int cy = TAB_Y, k, hit = n - 1;
            for (k = 0; k < n; k++) {
                int next_y = cy + (c_up(g_tab[c * MAX_COL + k]) ? step : 9);
                if (k == n - 1 || my < next_y) { hit = k; break; }
                cy = next_y;
            }
            if (sp_is_valid_run(c, hit)) {
                if (g_sel_col == c && g_sel_idx == hit) {
                    g_sel_col = -1;
                    g_dirty_col[c] = 1;
                } else {
                    if (g_sel_col >= 0) g_dirty_col[g_sel_col] = 1;
                    g_sel_col = c; g_sel_idx = hit;
                    g_dirty_col[c] = 1;
                }
            } else if (g_sel_col >= 0) {
                g_dirty_col[g_sel_col] = 1;
                g_sel_col = -1;
            }
            return;
        }
    }
    if (g_sel_col >= 0) {
        g_dirty_col[g_sel_col] = 1;
        g_sel_col = -1;
    }
}

int main(void) {
    int demo = 0;
    if (sys_argc() > 1) {
        char *a1 = (char *)sys_argv(1);
        if (a1 && a1[0] == '-' && a1[1] == 'd') demo = 1;
    }

    if (gfx_width() < W_SCR || gfx_height() < H_SCR) gfx_set_mode(W_SCR, H_SCR);
    rng_seed(ticks() ^ 0x591DE);
    sp_deal_new();

    if (demo) {
        /* Test deal + undo round-trip in demo mode! */
        sp_deal_row();
        sp_undo();
        sp_deal_row();
        sp_draw_full();
        puts("spider: 640x480 4-suit + undo demo frame OK\n");
        return 0;
    }

    sp_draw_full();
    while (1) {
        int ev = ps2_wait();
        int et = ev_type(ev);
        if (et == EV_QUIT) return 0;
        if (et == EV_MOUSE_DOWN) {
            sp_handle_click(ev_mx(ev), ev_my(ev));
        } else if (et == EV_MOUSE_RCLICK) {
            sp_undo();
        } else if (et == EV_KEY_DOWN) {
            int k = ev_key(ev);
            if (k == 'q' || k == 'Q' || k == KEY_ESC) return 0;
            if (k == 'r' || k == 'R') { sp_deal_new(); }
            else if (k == 'd' || k == 'D' || k == ' ') { sp_deal_row(); }
            else if (k == 'u' || k == 'U' || k == 'z' || k == 'Z') { sp_undo(); }
        }
        sp_draw_dirty();
    }
    return 0;
}
