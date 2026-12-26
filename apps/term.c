/* ============================================================================
 * MAYNIX Standalone Graphical Terminal Emulator (`apps/term.c` -> `/bin/term`)
 *   Uses `<libc/wm.h>` for a real draggable, resizable WM window, and routes
 *   command output through POSIX `pipe()` + `dup2()` + `sh_exec()`!
 *   Controls: Type commands + Enter, Drag titlebar/corner, [X] / ESC = Quit
 * ============================================================================ */

#include "../include/libc/wm.h"

#define TERM_COLS  56
#define TERM_ROWS  24
#define TERM_CELLS 1344

static char g_cells[TERM_CELLS];
static int  g_cx;
static int  g_cy;
static char g_in[64];
static int  g_in_len;
static char g_out_tmp[512];

static void term_scroll(void) {
    int r, c;
    for (r = 0; r < TERM_ROWS - 1; r++) {
        for (c = 0; c < TERM_COLS; c++) g_cells[r * TERM_COLS + c] = g_cells[(r + 1) * TERM_COLS + c];
    }
    for (c = 0; c < TERM_COLS; c++) g_cells[(TERM_ROWS - 1) * TERM_COLS + c] = ' ';
}

static void term_putc(int ch) {
    if (ch == '\r') return;
    if (ch == '\n') {
        g_cx = 0; g_cy++;
        if (g_cy >= TERM_ROWS) { term_scroll(); g_cy = TERM_ROWS - 1; }
        return;
    }
    if (ch == '\t') {
        int sp = 4 - (g_cx & 3);
        while (sp-- > 0) term_putc(' ');
        return;
    }
    if (ch >= 32 && ch < 127) {
        g_cells[g_cy * TERM_COLS + g_cx] = ch;
        g_cx++;
        if (g_cx >= TERM_COLS) {
            g_cx = 0; g_cy++;
            if (g_cy >= TERM_ROWS) { term_scroll(); g_cy = TERM_ROWS - 1; }
        }
    }
}

static void term_puts(const char *s) {
    int i = 0;
    while (s[i]) term_putc(s[i++]);
}

static void term_exec(const char *cmd) {
    term_puts("$ ");
    term_puts(cmd);
    term_putc('\n');

    /* Capture stdout & stderr via real OS pipe + dup2! */
    int pfd[2];
    if (pipe(pfd) < 0) { term_puts("term: pipe error\n"); return; }
    int s_out = dup(1);
    int s_err = dup(2);
    dup2(pfd[1], 1);
    dup2(pfd[1], 2);

    sh_exec(cmd);

    dup2(s_out, 1);
    dup2(s_err, 2);
    close(s_out);
    close(s_err);
    close(pfd[1]);

    int n = read(pfd[0], g_out_tmp, 511);
    close(pfd[0]);
    if (n > 0) {
        int i;
        for (i = 0; i < n; i++) term_putc(g_out_tmp[i]);
    }
}

static void term_draw(int wid) {
    wm_begin_draw(wid);
    int w = wm_width(), h = wm_height();
    int bg = rgb(10, 14, 22);
    int fg = rgb(200, 242, 212);
    wm_clear(bg);

    int max_r = sdiv(h - 22, 10);
    int max_c = sdiv(w - 10, 8);
    if (max_r > TERM_ROWS) max_r = TERM_ROWS;
    if (max_c > TERM_COLS) max_c = TERM_COLS;
    int start_r = (g_cy + 1 > max_r) ? (g_cy + 1 - max_r) : 0;

    int r, c;
    for (r = 0; r < max_r && start_r + r < TERM_ROWS; r++) {
        for (c = 0; c < max_c; c++) {
            int ch = g_cells[(start_r + r) * TERM_COLS + c];
            if (ch > 32 && ch < 127) wm_char(5 + c * 8, 4 + r * 10, ch, fg, bg);
        }
    }

    int py = h - 16;
    wm_rect(0, py - 2, w, 18, rgb(18, 28, 44));
    wm_text(4, py + 2, ">", rgb(100, 220, 255), rgb(18, 28, 44));
    wm_text(16, py + 2, g_in, rgb(255, 255, 255), rgb(18, 28, 44));
    wm_rect(16 + g_in_len * 8, py + 2, 6, 8, rgb(100, 240, 170));

    wm_end_draw(wid);
}

int main(void) {
    int demo = 0;
    if (sys_argc() > 1) {
        char *a1 = (char *)sys_argv(1);
        if (a1 && a1[0] == '-' && a1[1] == 'd') demo = 1;
    }

    int i;
    for (i = 0; i < TERM_CELLS; i++) g_cells[i] = ' ';
    g_cx = 0; g_cy = 0; g_in_len = 0; g_in[0] = 0;

    int wid = wm_create("Terminal (/bin/term)", 470, 290);
    if (wid < 0) return 1;

    term_exec("uname");
    term_exec("lshw");
    term_draw(wid);

    if (demo) {
        puts("term: windowed <libc/wm.h> demo frame OK\n");
        wm_destroy(wid);
        return 0;
    }

    while (1) {
        int ev = wm_wait_event(wid);
        int et = ev_type(ev);
        if (et == WM_EV_CLOSE) break;
        if (et == WM_EV_REDRAW) { term_draw(wid); continue; }
        if (et == WM_EV_KEY) {
            int k = ev_key(ev);
            if (k == KEY_ESC) break;
            if (k == 10 || k == 13) {
                g_in[g_in_len] = 0;
                if (g_in_len > 0) {
                    if (g_in[0] == 'e' && g_in[1] == 'x' && g_in[2] == 'i' && g_in[3] == 't' && g_in[4] == 0) break;
                    term_exec(g_in);
                }
                g_in_len = 0; g_in[0] = 0;
            } else if ((k == 8 || k == 127) && g_in_len > 0) {
                g_in[--g_in_len] = 0;
            } else if (k >= 32 && k < 127 && g_in_len < 62) {
                g_in[g_in_len++] = k; g_in[g_in_len] = 0;
            }
            term_draw(wid);
        }
    }
    wm_destroy(wid);
    return 0;
}
