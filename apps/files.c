/* ============================================================================
 * MAYNIX Standalone Graphical File Browser (`apps/files.c` -> `/bin/files`)
 *   Usage: files [dir]  (default: /)
 *   Controls: Click / Up-Down + Enter to browse, [UP] / Backspace = Parent, Q/ESC = Quit
 * ============================================================================ */

#include "../include/libc/gfx.h"

#define W_SCR   640
#define H_SCR   480
#define HUD_H   28
#define MAX_ENT 28

static char g_dir[64];
static char g_names[MAX_ENT * 20];
static int  g_types[MAX_ENT];
static int  g_sizes[MAX_ENT];
static int  g_count;
static int  g_sel;

static void s_cpy(char *d, const char *s, int cap) {
    int i = 0; while (s[i] && i < cap - 1) { d[i] = s[i]; i++; } d[i] = 0;
}
static int s_len(const char *s) { int n = 0; while (s[n]) n++; return n; }

static void fl_scan(void) {
    g_count = 0;
    g_sel = 0;
    int idx = 0;
    while (g_count < MAX_ENT) {
        char nm[20];
        int meta = sys_readdir((int)g_dir, idx, (int)nm);
        if (meta < 0) break;
        s_cpy(&g_names[g_count * 20], nm, 20);
        g_types[g_count] = meta & 7;
        g_sizes[g_count] = (meta >> 3) & 0xFFFF;
        g_count++;
        idx++;
    }
}

static void fl_up(void) {
    int len = s_len(g_dir);
    if (len <= 1) return;
    int i = len - 1;
    while (i > 0 && g_dir[i] != '/') i--;
    if (i == 0) { g_dir[0] = '/'; g_dir[1] = 0; }
    else g_dir[i] = 0;
    fl_scan();
}

static void fl_enter(int row) {
    if (row < 0 || row >= g_count) return;
    if (g_types[row] == 2) { /* FT_DIR */
        int len = s_len(g_dir);
        if (len > 1 && len < 62) { g_dir[len++] = '/'; g_dir[len] = 0; }
        const char *nm = &g_names[row * 20];
        int k = 0;
        while (nm[k] && len < 63) g_dir[len++] = nm[k++];
        g_dir[len] = 0;
        fl_scan();
    }
}

static void fl_draw(void) {
    int c_bg  = rgb(16, 22, 34);
    int c_hud = rgb(26, 40, 64);
    int c_wht = rgb(240, 246, 255);

    gfx_clear(c_bg);
    gfx_rect(0, 0, W_SCR, HUD_H, c_hud);
    gfx_text(10, 10, "FILES:", rgb(110, 215, 255), c_hud);
    gfx_text(66, 10, g_dir, rgb(255, 224, 96), c_hud);

    gfx_rect(460, 4, 52, 20, rgb(48, 86, 140));
    gfx_text(472, 10, "UP", c_wht, rgb(48, 86, 140));
    gfx_rect(520, 4, 56, 20, rgb(146, 48, 58));
    gfx_text(532, 10, "QUIT", c_wht, rgb(146, 48, 58));

    /* Column headers */
    gfx_rect(0, HUD_H, W_SCR, 20, rgb(22, 32, 50));
    gfx_text(16,  HUD_H + 6, "TYPE", rgb(150, 180, 220), rgb(22, 32, 50));
    gfx_text(88,  HUD_H + 6, "NAME", rgb(150, 180, 220), rgb(22, 32, 50));
    gfx_text(360, HUD_H + 6, "SIZE (bytes/words)", rgb(150, 180, 220), rgb(22, 32, 50));

    int i;
    for (i = 0; i < g_count; i++) {
        int ry = HUD_H + 24 + i * 15;
        int rbg = (i == g_sel) ? rgb(40, 74, 126) : c_bg;
        gfx_rect(8, ry - 2, W_SCR - 16, 14, rbg);
        int t = g_types[i];
        int tc = (t == 2) ? rgb(110, 200, 255) : ((t == 4) ? rgb(110, 245, 140) : c_wht);
        const char *tl = (t == 2) ? "<DIR>" : ((t == 4) ? "<BIN>" : ((t == 3) ? "<DEV>" : "FILE "));
        gfx_text(16, ry, tl, tc, rbg);
        gfx_text(88, ry, &g_names[i * 20], tc, rbg);
        gfx_int(360, ry, g_sizes[i], rgb(180, 204, 230), rbg);
    }

    gfx_rect(0, H_SCR - 20, W_SCR, 20, c_hud);
    gfx_text(12, H_SCR - 14, "Entries:", rgb(180, 200, 224), c_hud);
    gfx_int(82, H_SCR - 14, g_count, rgb(120, 245, 165), c_hud);
    gfx_text(280, H_SCR - 14, "Click/Enter:Open  Bksp:Up  Q/ESC:Quit", rgb(180, 200, 224), c_hud);

    gfx_present();
}

int main(void) {
    int demo = 0;
    s_cpy(g_dir, "/", 64);
    if (sys_argc() > 1) {
        char *a1 = (char *)sys_argv(1);
        if (a1 && a1[0] == '-' && a1[1] == 'd') demo = 1;
        else if (a1) s_cpy(g_dir, a1, 64);
    }

    if (gfx_width() < W_SCR || gfx_height() < H_SCR) gfx_set_mode(W_SCR, H_SCR);
    fl_scan();

    if (demo) {
        fl_draw();
        puts("files: 640x480 demo frame OK\n");
        return 0;
    }

    fl_draw();
    while (1) {
        int ev = ps2_wait();
        int et = ev_type(ev);
        if (et == EV_QUIT) return 0;
        if (et == EV_KEY_DOWN) {
            int k = ev_key(ev);
            if (k == 'q' || k == 'Q' || k == KEY_ESC) return 0;
            if (k == KEY_UP && g_sel > 0) { g_sel--; fl_draw(); }
            else if (k == KEY_DOWN && g_sel + 1 < g_count) { g_sel++; fl_draw(); }
            else if (k == 10 || k == 13) { fl_enter(g_sel); fl_draw(); }
            else if (k == 8 || k == 127) { fl_up(); fl_draw(); }
        } else if (et == EV_MOUSE_DOWN) {
            int mx = ev_mx(ev), my = ev_my(ev);
            if (my < HUD_H) {
                if (mx >= 460 && mx < 512) { fl_up(); fl_draw(); }
                else if (mx >= 520 && mx < 576) return 0;
            } else if (my >= HUD_H + 24) {
                int row = sdiv(my - (HUD_H + 24), 15);
                if (row >= 0 && row < g_count) {
                    if (row == g_sel) fl_enter(row);
                    else g_sel = row;
                    fl_draw();
                }
            }
        }
    }
    return 0;
}
