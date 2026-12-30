/* Terminal frontend: no framebuffer or window manager dependency. */
#include "smallweb_core.h"
static int tui_active;
static int tui_cols = 80, tui_rows = 24;

static void tui_text(const char *s, int cap) {
    int i;
    for (i = 0; s[i] && i < cap; i++) {
        int c = s[i] & 255;
        putchar(c >= 32 && c < 127 ? c : '?');
    }
}
static void browser_draw(void) {
    int i, row = 0, col = 0, mark = 0, visible, size, total = 1;
    if (!tui_active) return;
    size = tty_ctl(2, 0);
    if (size > 0) { tui_cols = size & 65535; tui_rows = (size >> 16) & 65535; }
    if (tui_cols < 20) tui_cols = 20;
    if (tui_rows < 6) tui_rows = 6;
    visible = tui_rows - 4;
    for (i = 0; i < br_length; i++) {
        if (br_text[i] == '\n') { total++; col = 0; }
        else if (++col >= tui_cols - 1) { total++; col = 0; }
    }
    col = 0;
    if (g_scroll > total - visible) g_scroll = total - visible;
    if (g_scroll < 0) g_scroll = 0;
    puts("\033[H\033[2JSmall Web | "); tui_text(g_url, tui_cols - 14); puts("\r\n");
    for (i = 0; i < br_length; i++) {
        int c = br_text[i];
        if (row >= g_scroll && row < g_scroll + visible) {
            int selected = g_focus > 0 && br_marks[i] == g_focus;
            if (selected != mark) { puts(selected ? "\033[7m" : "\033[0m"); mark = selected; }
            if (c == '\n') puts("\033[0m\r\n"); else putchar(c);
            if (c == '\n') mark = 0;
        }
        if (c == '\n') { row++; col = 0; }
        else if (++col >= tui_cols - 1) {
            if (row >= g_scroll && row < g_scroll + visible) puts("\033[0m\r\n");
            row++; col = 0; mark = 0;
        }
    }
    while (row < g_scroll + visible) { if (row >= g_scroll) puts("\r\n"); row++; }
    puts("\033[0m"); tui_text(g_status, tui_cols - 1); puts("\r\n");
    tui_text("j/k scroll  Space/u page  Tab/Enter link  o URL  b/f history  r reload  h home  q quit", tui_cols - 1); puts("\r\n");
    if (g_focus == -1) { puts("URL> "); tui_text(g_address, tui_cols - 6); }
    else if (g_focus > 0) tui_text(&br_links[(g_focus - 1) * BR_URL], tui_cols - 1);
    else puts("o: enter URL");
}
static void tui_reveal(void) {
    int i, row = 0, col = 0;
    for (i = 0; i < br_length; i++) {
        if (br_marks[i] == g_focus) { g_scroll = row; return; }
        if (br_text[i] == '\n') { row++; col = 0; }
        else if (++col >= tui_cols - 1) { row++; col = 0; }
    }
}
int main(void) {
    int i, demo = 0;
    const char *initial = "about:home";
    for (i = 1; i < u_argc(); i++) {
        const char *arg = u_argv(i);
        if (br_eq(arg, "-d")) demo = 1; else initial = arg;
    }
    browser_open(initial, 1);
    if (demo) {
        puts("smallweb-tui: "); puts(g_status); puts("\n"); puts(br_text);
        return g_hist_count ? 0 : 1;
    }
    tty_ctl(1, 1); tui_active = 1;
    puts("\033[?1049h");
    while (1) {
        int c, n;
        browser_draw(); c = getchar();
        if (c < 0) break;
        n = br_len(g_address);
        if (g_focus == -1) {
            if (c == 27) { g_focus = 0; br_copy(g_address, g_url, BR_URL); }
            else if (c == 10 || c == 13) browser_open(g_address, 1);
            else if (c == 8 || c == 127) {
                if (g_replace) n = 0; else if (n) n--;
                g_address[n] = 0; g_replace = 0;
            } else if (c >= 32 && c <= 126) {
                if (g_replace) { n = 0; g_replace = 0; }
                if (n < BR_URL - 1) { g_address[n++] = c; g_address[n] = 0; }
            }
        } else if (c == 'q') break;
        else if (c == 'o' || c == 12) { g_focus = -1; g_replace = 1; }
        else if (c == 'j') g_scroll++;
        else if (c == 'k') g_scroll--;
        else if (c == ' ') g_scroll += tui_rows - 4;
        else if (c == 'u') g_scroll -= tui_rows - 4;
        else if (c == 'b') browser_history(-1);
        else if (c == 'f') browser_history(1);
        else if (c == 'r') browser_open(g_url, 0);
        else if (c == 'h') browser_open("about:home", 1);
        else if (c == 9) { g_focus++; if (g_focus > br_nlinks) g_focus = 0; if (g_focus) tui_reveal(); }
        else if (c == 10 || c == 13) browser_follow(g_focus);
    }
    puts("\033[0m\033[?1049l"); tty_ctl(1, 0);
    return 0;
}
