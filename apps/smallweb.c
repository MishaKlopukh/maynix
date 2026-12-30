/* Graphical Gopher/Gemini browser. */
#define MAYNIX_GFX_LIBC 1
#include "../include/libc/wm.h"
#include "smallweb_core.h"
static int g_rows, g_wid, g_focus_row;
static int g_cols = 60, g_visible = 20;
/* One layout pass handles drawing, link hit testing, and resize reflow alike. */
static int browser_layout(int paint, int hit_x, int hit_y) {
    int i, x = 0, row = 0, hit = 0, bg = rgb(247, 249, 252);
    g_focus_row = -1;
    for (i = 0; i < br_length; i++) {
        int c = br_text[i], mark = br_marks[i], word = 0, j;
        if (c == '\n') { row++; x = 0; continue; }
        if (c != ' ' && (i == 0 || br_text[i - 1] == ' ' || br_text[i - 1] == '\n')) {
            j = i;
            while (j < br_length && br_text[j] != ' ' && br_text[j] != '\n' && word <= g_cols) { word++; j++; }
            if (word <= g_cols && x + word > g_cols) { row++; x = 0; }
        }
        if (x >= g_cols) { row++; x = 0; }
        if (mark && mark == g_focus && g_focus_row < 0) g_focus_row = row;
        if (row >= g_scroll && row < g_scroll + g_visible) {
            int y = 38 + (row - g_scroll) * 13;
            if (paint) {
                int col = mark ? rgb(32, 92, 188) : rgb(30, 40, 56);
                int cbg = mark && g_focus == mark ? rgb(212, 230, 255) : bg;
                wm_char(10 + x * 8, y, c, col, cbg);
                if (mark) wm_rect(10 + x * 8, y + 9, 8, 1, col);
            }
            if (hit_x >= 10 + x * 8 && hit_x < 18 + x * 8 && hit_y >= y && hit_y < y + 13) hit = mark;
        }
        x++;
    }
    g_rows = row + 1;
    return hit;
}

static void browser_draw(void) {
    int w, h, n, start;
    wm_begin_draw(g_wid);
    if (wm_skip_draw()) { wm_end_draw(g_wid); return; }
    w = wm_width(); h = wm_height();
    g_cols = sdiv(w - 30, 8); if (g_cols < 1) g_cols = 1;
    g_visible = sdiv(h - 62, 13); if (g_visible < 1) g_visible = 1;
    browser_layout(0, -1, -1);
    if (g_scroll > g_rows - g_visible) g_scroll = g_rows - g_visible;
    if (g_scroll < 0) g_scroll = 0;
    wm_clear(rgb(247, 249, 252));
    wm_rect(0, 0, w, 28, rgb(28, 43, 65));
    wm_text(6, 10, "<  >  R  H", rgb(220, 234, 255), rgb(28, 43, 65));
    wm_rect(94, 4, w - 98, 20, g_focus == -1 ? rgb(210, 229, 255) : rgb(236, 241, 248));
    n = sdiv(w - 114, 8); if (n < 1) n = 1;
    start = br_len(g_address) - n + (g_focus == -1 ? 1 : 0); if (start < 0) start = 0;
    if (n > br_len(g_address) - start) n = br_len(g_address) - start;
    wm_text_n(100, 10, g_address + start, n, rgb(25, 40, 65),
              g_focus == -1 ? rgb(210, 229, 255) : rgb(236, 241, 248));
    if (g_focus == -1) wm_char(100 + (br_len(g_address) - start) * 8, 10, '_', rgb(25, 40, 65), rgb(210, 229, 255));
    browser_layout(1, -1, -1);
    wm_rect(w - 12, 30, 10, h - 52, rgb(225, 231, 239));
    if (g_rows > g_visible) {
        int track = h - 56;
        int thumb = sdiv(track * g_visible, g_rows); if (thumb < 10) thumb = 10;
        int top = sdiv(g_scroll * (track - thumb), g_rows - g_visible);
        wm_rect(w - 11, 32 + top, 8, thumb, rgb(90, 130, 180));
    }
    wm_rect(0, h - 20, w, 20, rgb(226, 233, 242));
    wm_text(6, h - 13, g_status, rgb(45, 65, 90), rgb(226, 233, 242));
    wm_end_draw(g_wid);
}

int main(void) {
    int demo = 0, i;
    const char *initial = "about:home";
    for (i = 1; i < u_argc(); i++) {
        const char *arg = u_argv(i);
        if (br_eq(arg, "-d")) demo = 1;
        else initial = arg;
    }
    g_wid = wm_create("Small Web", 560, 390);
    if (g_wid < 0) return 1;
    browser_open(initial, 1);
    browser_draw();
    if (demo) {
        puts("smallweb: "); puts(g_status); puts(" chars="); u_putint(br_length);
        puts(" links="); u_putint(br_nlinks); puts("\n");
        if (g_hist_count) { puts("smallweb: page text:\n"); puts(br_text); puts("\n"); }
        wm_destroy(g_wid);
        return g_hist_count ? 0 : 1;
    }
    while (1) {
        int ev = wm_wait_event(g_wid), et = ev_type(ev);
        if (et == WM_EV_CLOSE) break;
        if (et == WM_EV_KEY) {
            int k = ev_key(ev), n = br_len(g_address);
            if (k == 12) { g_focus = -1; g_replace = 1; }
            else if (g_focus == -1) {
                if (k == KEY_ESC) { g_focus = 0; br_copy(g_address, g_url, BR_URL); }
                else if (k == 10 || k == 13) browser_open(g_address, 1);
                else if (k == 8 || k == 127) {
                    if (g_replace) g_address[0] = 0;
                    else if (n) g_address[n - 1] = 0;
                    g_replace = 0;
                } else if (k >= 32 && k <= 126) {
                    if (g_replace) { n = 0; g_replace = 0; }
                    if (n < BR_URL - 1) { g_address[n++] = k; g_address[n] = 0; }
                }
            } else if (k == KEY_UP) g_scroll--;
            else if (k == KEY_DOWN) g_scroll++;
            else if (k == KEY_PGUP) g_scroll -= g_visible;
            else if (k == KEY_PGDN || k == ' ') g_scroll += g_visible;
            else if (k == KEY_HOME) g_scroll = 0;
            else if (k == KEY_END) g_scroll = g_rows;
            else if (k == 9) {
                g_focus++; if (g_focus > br_nlinks) g_focus = 0;
                /* Reveal the selected link by finding its layout row. */
                if (g_focus) {
                    browser_layout(0, -1, -1);
                    if (g_focus_row >= 0 && (g_focus_row < g_scroll || g_focus_row >= g_scroll + g_visible))
                        g_scroll = g_focus_row;
                }
            } else if (k == 10 || k == 13) browser_follow(g_focus);
        } else if (et == WM_EV_MOUSE_DOWN) {
            int x = ev_mx(ev), y = ev_my(ev);
            if (y < 28) {
                if (x >= 94) { g_focus = -1; g_replace = 1; }
                else if (x < 24) browser_history(-1);
                else if (x < 48) browser_history(1);
                else if (x < 72) browser_open(g_url, 0);
                else browser_open("about:home", 1);
            } else if (x >= g_cols * 8 + 18) {
                if (y < wm_height() / 2) g_scroll -= g_visible;
                else g_scroll += g_visible;
            } else { g_focus = 0; browser_follow(browser_layout(0, x, y)); }
        } else if (et != WM_EV_REDRAW) continue;
        browser_draw();
    }
    wm_destroy(g_wid);
    return 0;
}
