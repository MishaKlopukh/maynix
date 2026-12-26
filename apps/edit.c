/* ============================================================================
 * MAYNIX Standalone Graphical Text Editor (`apps/edit.c` -> `/bin/edit`)
 *   Usage: edit [file]  (default: /etc/wm.conf)
 *   Controls: Type to edit, Arrows/Click to move, [SAVE] = Save, ESC = Quit
 * ============================================================================ */

#include "../include/libc/gfx.h"

#define W_SCR    640
#define H_SCR    480
#define HUD_H    28
#define ED_ROWS  34
#define ED_COLS  72

static char g_path[64];
static char g_lines[ED_ROWS * ED_COLS];
static char g_raw[2048];
static int  g_nlines;
static int  g_row;
static int  g_col;
static int  g_dirty;
static char g_msg[32];

static int s_len(const char *s) { int n = 0; while (s[n]) n++; return n; }
static void s_cpy(char *d, const char *s, int cap) {
    int i = 0; while (s[i] && i < cap - 1) { d[i] = s[i]; i++; } d[i] = 0;
}

static char *ed_line(int r) { return &g_lines[r * ED_COLS]; }

static void ed_load(const char *path) {
    s_cpy(g_path, path, 64);
    int r;
    for (r = 0; r < ED_ROWS; r++) ed_line(r)[0] = 0;
    g_nlines = 1; g_row = 0; g_col = 0; g_dirty = 0;
    s_cpy(g_msg, "Loaded", 32);

    int fd = open(path, 0); /* O_RDONLY */
    if (fd < 0) { s_cpy(g_msg, "New file", 32); return; }
    int n = read(fd, g_raw, 2047);
    close(fd);
    if (n <= 0) return;
    g_raw[n] = 0;

    int i = 0, col = 0;
    r = 0;
    while (i < n && r < ED_ROWS) {
        char c = g_raw[i++];
        if (c == '\n') { ed_line(r)[col] = 0; r++; col = 0; }
        else if (c >= 32 && c < 127 && col < ED_COLS - 1) { ed_line(r)[col++] = c; }
    }
    if (r < ED_ROWS) ed_line(r)[col] = 0;
    g_nlines = (col > 0 || r == 0) ? (r + 1) : r;
    if (g_nlines > ED_ROWS) g_nlines = ED_ROWS;
}

static void ed_save(void) {
    int fd = open(g_path, 13); /* O_WRONLY | O_CREAT | O_TRUNC */
    if (fd < 0) { s_cpy(g_msg, "Save error!", 32); return; }
    int r;
    for (r = 0; r < g_nlines; r++) {
        char *ln = ed_line(r);
        int len = s_len(ln);
        if (len > 0) write(fd, ln, len);
        char nl = '\n';
        write(fd, &nl, 1);
    }
    close(fd);
    g_dirty = 0;
    s_cpy(g_msg, "Saved!", 32);
}

static void ed_draw(void) {
    int c_bg  = rgb(18, 24, 36);
    int c_hud = rgb(26, 40, 64);
    int c_wht = rgb(240, 245, 255);

    gfx_clear(c_bg);
    gfx_rect(0, 0, W_SCR, HUD_H, c_hud);
    gfx_text(10, 10, "MAYNIX EDIT:", rgb(110, 215, 255), c_hud);
    gfx_text(114, 10, g_path, rgb(255, 224, 96), c_hud);

    /* [SAVE] and [QUIT] buttons */
    gfx_rect(460, 4, 56, 20, rgb(42, 124, 68));
    gfx_text(472, 10, "SAVE", c_wht, rgb(42, 124, 68));
    gfx_rect(524, 4, 56, 20, rgb(146, 48, 58));
    gfx_text(536, 10, "QUIT", c_wht, rgb(146, 48, 58));
    if (g_dirty) gfx_text(590, 10, "[*]", rgb(255, 160, 96), c_hud);

    /* Text canvas */
    int r;
    for (r = 0; r < g_nlines && r < ED_ROWS; r++) {
        int ry = HUD_H + 8 + r * 12;
        int lbg = (r == g_row) ? rgb(26, 36, 56) : c_bg;
        gfx_rect(0, ry - 1, W_SCR, 12, lbg);
        gfx_int(6, ry, r + 1, rgb(100, 128, 168), lbg);
        gfx_text(38, ry, ed_line(r), c_wht, lbg);
    }
    /* Cursor */
    int cx = 38 + g_col * 8;
    int cy = HUD_H + 8 + g_row * 12;
    gfx_rect(cx, cy, 2, 10, rgb(100, 250, 160));

    /* Bottom status bar */
    gfx_rect(0, H_SCR - 20, W_SCR, 20, c_hud);
    gfx_text(10, H_SCR - 14, g_msg, rgb(120, 245, 165), c_hud);
    gfx_text(220, H_SCR - 14, "Ln:", rgb(180, 200, 224), c_hud);
    gfx_int(248, H_SCR - 14, g_row + 1, c_wht, c_hud);
    gfx_text(286, H_SCR - 14, "Col:", rgb(180, 200, 224), c_hud);
    gfx_int(322, H_SCR - 14, g_col + 1, c_wht, c_hud);
    gfx_text(440, H_SCR - 14, "ESC:Quit  Click SAVE", rgb(180, 200, 224), c_hud);

    gfx_present();
}

static void ed_key(int k) {
    char *ln = ed_line(g_row);
    int len = s_len(ln);
    if (k == KEY_UP) {
        if (g_row > 0) g_row--;
        int nl = s_len(ed_line(g_row));
        if (g_col > nl) g_col = nl;
    } else if (k == KEY_DOWN) {
        if (g_row + 1 < g_nlines) g_row++;
        int nl = s_len(ed_line(g_row));
        if (g_col > nl) g_col = nl;
    } else if (k == KEY_LEFT) {
        if (g_col > 0) g_col--;
    } else if (k == KEY_RIGHT) {
        if (g_col < len) g_col++;
    } else if (k == 8 || k == 127) {
        if (g_col > 0) {
            int i;
            for (i = g_col - 1; i < len; i++) ln[i] = ln[i + 1];
            g_col--; g_dirty = 1;
        }
    } else if (k == 10 || k == 13) {
        if (g_nlines < ED_ROWS) {
            int r;
            for (r = g_nlines; r > g_row + 1; r--) s_cpy(ed_line(r), ed_line(r - 1), ED_COLS);
            s_cpy(ed_line(g_row + 1), &ln[g_col], ED_COLS);
            ln[g_col] = 0;
            g_nlines++; g_row++; g_col = 0; g_dirty = 1;
        }
    } else if (k >= 32 && k < 127 && len < ED_COLS - 1) {
        int i;
        for (i = len + 1; i > g_col; i--) ln[i] = ln[i - 1];
        ln[g_col++] = k;
        g_dirty = 1;
    }
}

int main(void) {
    int demo = 0;
    const char *path = "/etc/wm.conf";
    if (sys_argc() > 1) {
        char *a1 = (char *)sys_argv(1);
        if (a1 && a1[0] == '-' && a1[1] == 'd') demo = 1;
        else if (a1) path = a1;
    }

    if (gfx_width() < W_SCR || gfx_height() < H_SCR) gfx_set_mode(W_SCR, H_SCR);
    ed_load(path);

    if (demo) {
        ed_draw();
        puts("edit: 640x480 demo frame OK\n");
        return 0;
    }

    ed_draw();
    while (1) {
        int ev = ps2_wait();
        int et = ev_type(ev);
        if (et == EV_QUIT) return 0;
        if (et == EV_KEY_DOWN) {
            int k = ev_key(ev);
            if (k == KEY_ESC) return 0;
            ed_key(k);
            ed_draw();
        } else if (et == EV_MOUSE_DOWN) {
            int mx = ev_mx(ev), my = ev_my(ev);
            if (my < HUD_H) {
                if (mx >= 460 && mx < 516) { ed_save(); ed_draw(); }
                else if (mx >= 524 && mx < 580) return 0;
            } else if (my >= HUD_H + 8 && my < H_SCR - 20) {
                int r = sdiv(my - (HUD_H + 8), 12);
                int c = sdiv(mx - 38, 8);
                if (r >= 0 && r < g_nlines) {
                    g_row = r;
                    int len = s_len(ed_line(r));
                    g_col = (c < 0) ? 0 : (c > len ? len : c);
                    ed_draw();
                }
            }
        }
    }
    return 0;
}
