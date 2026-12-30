/* ============================================================================
 * MAYNIX Graphical VT100/ANSI Terminal Emulator (`apps/term.c` -> `/bin/term`)
 *
 *   Real PTY-backed terminal emulator inside a draggable, resizable WM window:
 *   - Opens a kernel PTY pair via `openpty()` and spawns `/bin/sh -i` (or a
 *     custom command passed via argv) preemptively with `SPAWN_PREEMPT |
 *     SPAWN_NOWAIT`, attached to the slave PTY on stdin/stdout/stderr.
 *   - Full VT100/ANSI/CSI/OSC emulation: cursor motion, scroll regions
 *     (DECSTBM), insert/delete chars & lines, SGR 16-color + bold/dim/ul/rev,
 *     deferred wrap, cursor save/restore, DSR queries, alternate screen buffer
 *     (?47/?1047/?1049), cursor visibility (?25), DECCKM (?1), DECAWM (?7),
 *     OSC 0/2 window title updates, and circular scrollback (PgUp/PgDn).
 *   - Full keyboard translation including ESC, Tab, Ctrl-A..Z, Ctrl-[\]^_,
 *     arrows, Home, End, Delete, PgUp, PgDn.
 *   - Dynamic resize notifying kernel PTY via `pty_set_size()`.
 * ============================================================================ */

#include "../include/libc/wm.h"

#define TERM_MAX_COLS  96
#define TERM_MAX_ROWS  40
#define TERM_GRID_SZ   (TERM_MAX_ROWS * TERM_MAX_COLS)
#define SB_LINES       128
#define SB_SZ          (SB_LINES * TERM_MAX_COLS)

#define CELL_W         8
#define CELL_H         10
#define PAD_X          2
#define PAD_Y          2

#define COL_DEF_FG     16
#define COL_DEF_BG     17

#define ATTR_BOLD      1
#define ATTR_DIM       2
#define ATTR_UL        4
#define ATTR_REV       8

#define ST_NORM        0
#define ST_ESC         1
#define ST_CSI         2
#define ST_OSC         3
#define ST_OSC_ESC     4
#define ST_CHARSET     5

#define CSI_MAX_PARAMS 8

static int *g_scr;
static int *g_alt;
static int *g_sb;
static int  g_sb_head;
static int  g_sb_count;
static int  g_view_off;

static int  g_wid;
static int  g_master_fd;
static int  g_cols;
static int  g_rows;
static int  g_cx;
static int  g_cy;
static int  g_fg;
static int  g_bg;
static int  g_attr;
static int  g_scx;
static int  g_scy;
static int  g_sfg;
static int  g_sbg;
static int  g_sattr;
static int  g_scroll_top;
static int  g_scroll_bot;
static int  g_pending_wrap;
static int  g_cursor_vis;
static int  g_decckm;
static int  g_decawm;
static int  g_in_alt;
static int  g_dirty;

static int  g_st;
static int  g_csi_priv;
static int  g_csi_params[CSI_MAX_PARAMS];
static int  g_csi_nparams;
static int  g_csi_has_num;
static int  g_csi_cur;

static char g_osc_buf[64];
static int  g_osc_len;

static int  g_palette[18];
static int  g_pal_dim[18];
static char g_io_buf[512];

static char g_row_dirty[TERM_MAX_ROWS];
static int  g_full_redraw;
static int  g_prev_cx;
static int  g_prev_cy;
static int  g_prev_view_off;

static void term_mark_row(int r) {
    if (r >= 0 && r < TERM_MAX_ROWS) g_row_dirty[r] = 1;
}

static void term_mark_all(void) {
    g_full_redraw = 1;
    int r;
    for (r = 0; r < TERM_MAX_ROWS; r++) g_row_dirty[r] = 1;
}

static int pack_cell(int ch, int fg, int bg, int attr) {
    return (ch & 0xFF) | ((fg & 0x1F) << 8) | ((bg & 0x1F) << 13) | ((attr & 0x0F) << 18);
}

static int cell_ch(int c)   { return c & 0xFF; }
static int cell_fg(int c)   { return (c >> 8) & 0x1F; }
static int cell_bg(int c)   { return (c >> 13) & 0x1F; }
static int cell_attr(int c) { return (c >> 18) & 0x0F; }

static int blank_cell(void) {
    return pack_cell(' ', g_fg, g_bg, 0);
}

static int def_blank_cell(void) {
    return pack_cell(' ', COL_DEF_FG, COL_DEF_BG, 0);
}

static int *active_buf(void) {
    return g_in_alt ? g_alt : g_scr;
}

static void init_palette(void) {
    /* Standard ANSI 0..7 */
    g_palette[0]  = rgb(20, 26, 38);
    g_palette[1]  = rgb(214, 78, 86);
    g_palette[2]  = rgb(92, 200, 118);
    g_palette[3]  = rgb(224, 188, 86);
    g_palette[4]  = rgb(92, 148, 232);
    g_palette[5]  = rgb(188, 118, 218);
    g_palette[6]  = rgb(84, 198, 212);
    g_palette[7]  = rgb(204, 214, 224);
    /* Bright ANSI 8..15 */
    g_palette[8]  = rgb(98, 114, 136);
    g_palette[9]  = rgb(246, 118, 126);
    g_palette[10] = rgb(132, 236, 152);
    g_palette[11] = rgb(252, 224, 124);
    g_palette[12] = rgb(136, 186, 255);
    g_palette[13] = rgb(222, 158, 246);
    g_palette[14] = rgb(130, 234, 244);
    g_palette[15] = rgb(246, 250, 255);
    /* Default fg/bg */
    g_palette[COL_DEF_FG] = rgb(216, 230, 242);
    g_palette[COL_DEF_BG] = rgb(12, 17, 27);

    int i;
    for (i = 0; i < 18; i++) {
        int col = g_palette[i];
        int r = ((col >> 16) & 255) >> 1;
        int g = ((col >> 8) & 255) >> 1;
        int b = (col & 255) >> 1;
        g_pal_dim[i] = rgb(r + 20, g + 24, b + 32);
    }
}

static void clear_row_buf(int *buf, int r, int fill) {
    int c;
    int off = r * TERM_MAX_COLS;
    for (c = 0; c < TERM_MAX_COLS; c++) buf[off + c] = fill;
}

static void clear_screen_buf(int *buf, int fill) {
    int i;
    for (i = 0; i < TERM_GRID_SZ; i++) buf[i] = fill;
}

static void term_reset_state(void) {
    g_cx = 0;
    g_cy = 0;
    g_fg = COL_DEF_FG;
    g_bg = COL_DEF_BG;
    g_attr = 0;
    g_scx = 0;
    g_scy = 0;
    g_sfg = COL_DEF_FG;
    g_sbg = COL_DEF_BG;
    g_sattr = 0;
    g_scroll_top = 0;
    g_scroll_bot = g_rows - 1;
    g_pending_wrap = 0;
    g_cursor_vis = 1;
    g_decckm = 0;
    g_decawm = 1;
    g_in_alt = 0;
    g_st = ST_NORM;
    g_csi_priv = 0;
    g_csi_nparams = 0;
    g_csi_has_num = 0;
    g_csi_cur = 0;
    g_osc_len = 0;
    g_sb_head = 0;
    g_sb_count = 0;
    g_view_off = 0;
    int fill = def_blank_cell();
    clear_screen_buf(g_scr, fill);
    clear_screen_buf(g_alt, fill);
    int i;
    for (i = 0; i < SB_SZ; i++) g_sb[i] = fill;
    g_prev_cx = 0;
    g_prev_cy = 0;
    g_prev_view_off = 0;
    term_mark_all();
    g_dirty = 1;
}

static void term_clamp_cursor(void) {
    if (g_cx < 0) g_cx = 0;
    if (g_cx >= g_cols) g_cx = g_cols - 1;
    if (g_cy < 0) g_cy = 0;
    if (g_cy >= g_rows) g_cy = g_rows - 1;
}

static void sb_push_row(int *src_row) {
    int c;
    int dst = g_sb_head * TERM_MAX_COLS;
    for (c = 0; c < TERM_MAX_COLS; c++) g_sb[dst + c] = src_row[c];
    g_sb_head = g_sb_head + 1;
    if (g_sb_head >= SB_LINES) g_sb_head = 0;
    if (g_sb_count < SB_LINES) g_sb_count++;
}

static void term_scroll_up_region(int top, int bot, int n) {
    if (top < 0) top = 0;
    if (bot >= g_rows) bot = g_rows - 1;
    if (top > bot || n <= 0) return;
    int h = bot - top + 1;
    if (n > h) n = h;
    int *buf = active_buf();
    int fill = blank_cell();
    int i, r, c;
    if (!g_in_alt && top == 0) {
        for (i = 0; i < n; i++) sb_push_row(&buf[i * TERM_MAX_COLS]);
    }
    for (r = top; r <= bot - n; r++) {
        int dst = r * TERM_MAX_COLS;
        int src = (r + n) * TERM_MAX_COLS;
        for (c = 0; c < g_cols; c++) buf[dst + c] = buf[src + c];
    }
    for (r = bot - n + 1; r <= bot; r++) {
        clear_row_buf(buf, r, fill);
    }
    term_mark_all();
    g_dirty = 1;
}

static void term_scroll_down_region(int top, int bot, int n) {
    if (top < 0) top = 0;
    if (bot >= g_rows) bot = g_rows - 1;
    if (top > bot || n <= 0) return;
    int h = bot - top + 1;
    if (n > h) n = h;
    int *buf = active_buf();
    int fill = blank_cell();
    int r, c;
    for (r = bot; r >= top + n; r--) {
        int dst = r * TERM_MAX_COLS;
        int src = (r - n) * TERM_MAX_COLS;
        for (c = 0; c < g_cols; c++) buf[dst + c] = buf[src + c];
    }
    for (r = top; r < top + n; r++) {
        clear_row_buf(buf, r, fill);
    }
    term_mark_all();
    g_dirty = 1;
}

static void term_index(void) {
    if (g_cy == g_scroll_bot) {
        term_scroll_up_region(g_scroll_top, g_scroll_bot, 1);
    } else if (g_cy < g_rows - 1) {
        g_cy++;
    }
}

static void term_rev_index(void) {
    if (g_cy == g_scroll_top) {
        term_scroll_down_region(g_scroll_top, g_scroll_bot, 1);
    } else if (g_cy > 0) {
        g_cy--;
    }
}

static void term_save_cursor(void) {
    g_scx = g_cx;
    g_scy = g_cy;
    g_sfg = g_fg;
    g_sbg = g_bg;
    g_sattr = g_attr;
}

static void term_restore_cursor(void) {
    g_cx = g_scx;
    g_cy = g_scy;
    g_fg = g_sfg;
    g_bg = g_sbg;
    g_attr = g_sattr;
    g_pending_wrap = 0;
    term_clamp_cursor();
}

static void term_enter_alt(int clear_alt) {
    if (!g_in_alt) {
        term_save_cursor();
        g_in_alt = 1;
        g_view_off = 0;
        g_pending_wrap = 0;
        if (clear_alt) {
            clear_screen_buf(g_alt, def_blank_cell());
            g_cx = 0;
            g_cy = 0;
        }
        g_scroll_top = 0;
        g_scroll_bot = g_rows - 1;
        term_mark_all();
        g_dirty = 1;
    }
}

static void term_leave_alt(void) {
    if (g_in_alt) {
        g_in_alt = 0;
        term_restore_cursor();
        g_scroll_top = 0;
        g_scroll_bot = g_rows - 1;
        term_mark_all();
        g_dirty = 1;
    }
}

static void term_put_reply(const char *s) {
    if (g_master_fd < 0) return;
    int len = 0;
    while (s[len]) len++;
    if (len > 0) write(g_master_fd, s, len);
}

static int append_num(char *dst, int p, int v) {
    if (v <= 0) { dst[p++] = '0'; return p; }
    char tmp[12];
    int t = 0;
    while (v > 0 && t < 11) {
        tmp[t++] = '0' + smod(v, 10);
        v = sdiv(v, 10);
    }
    while (t > 0) dst[p++] = tmp[--t];
    return p;
}

static void term_send_cpr(void) {
    char buf[24];
    int p = 0;
    buf[p++] = 27;
    buf[p++] = '[';
    p = append_num(buf, p, g_cy + 1);
    buf[p++] = ';';
    p = append_num(buf, p, g_cx + 1);
    buf[p++] = 'R';
    buf[p] = 0;
    term_put_reply(buf);
}

static int csi_param(int idx, int defv) {
    if (idx >= g_csi_nparams) return defv;
    int v = g_csi_params[idx];
    return (v == 0) ? defv : v;
}

static int csi_param_raw(int idx, int defv) {
    if (idx >= g_csi_nparams) return defv;
    return g_csi_params[idx];
}

static void term_handle_sgr(void) {
    if (g_csi_nparams == 0) {
        g_fg = COL_DEF_FG;
        g_bg = COL_DEF_BG;
        g_attr = 0;
        return;
    }
    int i;
    for (i = 0; i < g_csi_nparams; i++) {
        int p = g_csi_params[i];
        if (p == 0) {
            g_fg = COL_DEF_FG;
            g_bg = COL_DEF_BG;
            g_attr = 0;
        } else if (p == 1) {
            g_attr = g_attr | ATTR_BOLD;
        } else if (p == 2) {
            g_attr = g_attr | ATTR_DIM;
        } else if (p == 4) {
            g_attr = g_attr | ATTR_UL;
        } else if (p == 7) {
            g_attr = g_attr | ATTR_REV;
        } else if (p == 22) {
            g_attr = g_attr & ~(ATTR_BOLD | ATTR_DIM);
        } else if (p == 24) {
            g_attr = g_attr & ~ATTR_UL;
        } else if (p == 27) {
            g_attr = g_attr & ~ATTR_REV;
        } else if (p >= 30 && p <= 37) {
            g_fg = p - 30;
        } else if (p == 39) {
            g_fg = COL_DEF_FG;
        } else if (p >= 40 && p <= 47) {
            g_bg = p - 40;
        } else if (p == 49) {
            g_bg = COL_DEF_BG;
        } else if (p >= 90 && p <= 97) {
            g_fg = p - 90 + 8;
        } else if (p >= 100 && p <= 107) {
            g_bg = p - 100 + 8;
        }
    }
}

static void term_handle_csi(int fin) {
    if (g_csi_has_num || g_csi_nparams > 0) {
        if (g_csi_nparams < CSI_MAX_PARAMS) {
            g_csi_params[g_csi_nparams++] = g_csi_cur;
        }
    }

    int *buf = active_buf();
    if (g_csi_priv) {
        if (fin == 'h' || fin == 'l') {
            int on = (fin == 'h');
            int i;
            for (i = 0; i < g_csi_nparams; i++) {
                int p = g_csi_params[i];
                if (p == 1) g_decckm = on;
                else if (p == 7) g_decawm = on;
                else if (p == 25) { g_cursor_vis = on; g_dirty = 1; }
                else if (p == 47 || p == 1047) {
                    if (on) term_enter_alt(0);
                    else term_leave_alt();
                } else if (p == 1049) {
                    if (on) term_enter_alt(1);
                    else term_leave_alt();
                }
            }
        }
        return;
    }

    if (fin == 'A') {
        g_cy -= csi_param(0, 1);
        g_pending_wrap = 0;
        term_clamp_cursor();
        g_dirty = 1;
    } else if (fin == 'B') {
        g_cy += csi_param(0, 1);
        g_pending_wrap = 0;
        term_clamp_cursor();
        g_dirty = 1;
    } else if (fin == 'C') {
        g_cx += csi_param(0, 1);
        g_pending_wrap = 0;
        term_clamp_cursor();
        g_dirty = 1;
    } else if (fin == 'D') {
        g_cx -= csi_param(0, 1);
        g_pending_wrap = 0;
        term_clamp_cursor();
        g_dirty = 1;
    } else if (fin == 'E') {
        g_cy += csi_param(0, 1);
        g_cx = 0;
        g_pending_wrap = 0;
        term_clamp_cursor();
        g_dirty = 1;
    } else if (fin == 'F') {
        g_cy -= csi_param(0, 1);
        g_cx = 0;
        g_pending_wrap = 0;
        term_clamp_cursor();
        g_dirty = 1;
    } else if (fin == 'G' || fin == '`') {
        g_cx = csi_param(0, 1) - 1;
        g_pending_wrap = 0;
        term_clamp_cursor();
        g_dirty = 1;
    } else if (fin == 'd') {
        g_cy = csi_param(0, 1) - 1;
        g_pending_wrap = 0;
        term_clamp_cursor();
        g_dirty = 1;
    } else if (fin == 'H' || fin == 'f') {
        g_cy = csi_param(0, 1) - 1;
        g_cx = csi_param(1, 1) - 1;
        g_pending_wrap = 0;
        term_clamp_cursor();
        g_dirty = 1;
    } else if (fin == 's') {
        term_save_cursor();
    } else if (fin == 'u') {
        term_restore_cursor();
        g_dirty = 1;
    } else if (fin == 'J') {
        int mode = csi_param_raw(0, 0);
        int fill = blank_cell();
        int r, c;
        if (mode == 0) {
            int off = g_cy * TERM_MAX_COLS;
            for (c = g_cx; c < TERM_MAX_COLS; c++) buf[off + c] = fill;
            for (r = g_cy + 1; r < g_rows; r++) clear_row_buf(buf, r, fill);
        } else if (mode == 1) {
            for (r = 0; r < g_cy; r++) clear_row_buf(buf, r, fill);
            int off = g_cy * TERM_MAX_COLS;
            for (c = 0; c <= g_cx && c < TERM_MAX_COLS; c++) buf[off + c] = fill;
        } else if (mode == 2) {
            clear_screen_buf(buf, fill);
        } else if (mode == 3) {
            clear_screen_buf(buf, fill);
            g_sb_head = 0;
            g_sb_count = 0;
            g_view_off = 0;
        }
        term_mark_all();
        g_dirty = 1;
    } else if (fin == 'K') {
        int mode = csi_param_raw(0, 0);
        int fill = blank_cell();
        int off = g_cy * TERM_MAX_COLS;
        int c;
        if (mode == 0) {
            for (c = g_cx; c < TERM_MAX_COLS; c++) buf[off + c] = fill;
        } else if (mode == 1) {
            for (c = 0; c <= g_cx && c < TERM_MAX_COLS; c++) buf[off + c] = fill;
        } else if (mode == 2) {
            clear_row_buf(buf, g_cy, fill);
        }
        term_mark_row(g_cy);
        g_dirty = 1;
    } else if (fin == 'X') {
        int n = csi_param(0, 1);
        int fill = blank_cell();
        int off = g_cy * TERM_MAX_COLS;
        int c;
        for (c = g_cx; c < g_cx + n && c < g_cols; c++) buf[off + c] = fill;
        term_mark_row(g_cy);
        g_dirty = 1;
    } else if (fin == 'L') {
        int n = csi_param(0, 1);
        if (g_cy >= g_scroll_top && g_cy <= g_scroll_bot) {
            term_scroll_down_region(g_cy, g_scroll_bot, n);
        }
    } else if (fin == 'M') {
        int n = csi_param(0, 1);
        if (g_cy >= g_scroll_top && g_cy <= g_scroll_bot) {
            term_scroll_up_region(g_cy, g_scroll_bot, n);
        }
    } else if (fin == '@') {
        int n = csi_param(0, 1);
        int off = g_cy * TERM_MAX_COLS;
        int fill = blank_cell();
        int c;
        if (n > g_cols - g_cx) n = g_cols - g_cx;
        for (c = g_cols - 1; c >= g_cx + n; c--) buf[off + c] = buf[off + c - n];
        for (c = g_cx; c < g_cx + n; c++) buf[off + c] = fill;
        term_mark_row(g_cy);
        g_dirty = 1;
    } else if (fin == 'P') {
        int n = csi_param(0, 1);
        int off = g_cy * TERM_MAX_COLS;
        int fill = blank_cell();
        int c;
        if (n > g_cols - g_cx) n = g_cols - g_cx;
        for (c = g_cx; c < g_cols - n; c++) buf[off + c] = buf[off + c + n];
        for (c = g_cols - n; c < g_cols; c++) buf[off + c] = fill;
        term_mark_row(g_cy);
        g_dirty = 1;
    } else if (fin == 'S') {
        term_scroll_up_region(g_scroll_top, g_scroll_bot, csi_param(0, 1));
    } else if (fin == 'T') {
        term_scroll_down_region(g_scroll_top, g_scroll_bot, csi_param(0, 1));
    } else if (fin == 'r') {
        int top = csi_param(0, 1) - 1;
        int bot = csi_param(1, g_rows) - 1;
        if (top < 0) top = 0;
        if (bot >= g_rows) bot = g_rows - 1;
        if (top < bot) {
            g_scroll_top = top;
            g_scroll_bot = bot;
        } else {
            g_scroll_top = 0;
            g_scroll_bot = g_rows - 1;
        }
        g_cx = 0;
        g_cy = 0;
        g_pending_wrap = 0;
    } else if (fin == 'm') {
        term_handle_sgr();
    } else if (fin == 'n') {
        int mode = csi_param_raw(0, 0);
        if (mode == 5) term_put_reply("\x1b[0n");
        else if (mode == 6) term_send_cpr();
    }
}

static void term_finish_osc(void) {
    g_osc_buf[g_osc_len] = 0;
    if (g_osc_len >= 2 && (g_osc_buf[0] == '0' || g_osc_buf[0] == '2') && g_osc_buf[1] == ';') {
        wm_set_title(g_wid, &g_osc_buf[2]);
        g_dirty = 1;
    }
    g_osc_len = 0;
}

static void term_feed_char(int ch) {
    ch = ch & 0xFF;

    if (g_st == ST_OSC) {
        if (ch == 7) {
            term_finish_osc();
            g_st = ST_NORM;
        } else if (ch == 27) {
            g_st = ST_OSC_ESC;
        } else if (g_osc_len < 62) {
            g_osc_buf[g_osc_len++] = ch;
        }
        return;
    }
    if (g_st == ST_OSC_ESC) {
        if (ch == '\\') term_finish_osc();
        g_st = ST_NORM;
        return;
    }
    if (g_st == ST_CHARSET) {
        g_st = ST_NORM;
        return;
    }
    if (g_st == ST_ESC) {
        if (ch == '[') {
            g_st = ST_CSI;
            g_csi_priv = 0;
            g_csi_nparams = 0;
            g_csi_has_num = 0;
            g_csi_cur = 0;
        } else if (ch == ']') {
            g_st = ST_OSC;
            g_osc_len = 0;
        } else if (ch == '(' || ch == ')' || ch == '*' || ch == '+') {
            g_st = ST_CHARSET;
        } else if (ch == '7') {
            term_save_cursor();
            g_st = ST_NORM;
        } else if (ch == '8') {
            term_restore_cursor();
            g_dirty = 1;
            g_st = ST_NORM;
        } else if (ch == 'D') {
            term_index();
            g_dirty = 1;
            g_st = ST_NORM;
        } else if (ch == 'E') {
            g_cx = 0;
            g_pending_wrap = 0;
            term_index();
            g_dirty = 1;
            g_st = ST_NORM;
        } else if (ch == 'M') {
            term_rev_index();
            g_dirty = 1;
            g_st = ST_NORM;
        } else if (ch == 'c') {
            term_reset_state();
        } else {
            g_st = ST_NORM;
        }
        return;
    }
    if (g_st == ST_CSI) {
        if (ch == '?') {
            g_csi_priv = 1;
        } else if (ch >= '0' && ch <= '9') {
            g_csi_cur = g_csi_cur * 10 + (ch - '0');
            if (g_csi_cur > 9999) g_csi_cur = 9999;
            g_csi_has_num = 1;
        } else if (ch == ';') {
            if (g_csi_nparams < CSI_MAX_PARAMS) g_csi_params[g_csi_nparams++] = g_csi_cur;
            g_csi_cur = 0;
            g_csi_has_num = 0;
        } else if (ch >= 0x40 && ch <= 0x7E) {
            term_handle_csi(ch);
            g_st = ST_NORM;
        } else if (ch == 27) {
            g_st = ST_ESC;
        }
        return;
    }

    /* ST_NORM */
    if (ch == 27) {
        g_st = ST_ESC;
    } else if (ch == 7) {
        /* BEL ignored */
    } else if (ch == 8) {
        g_pending_wrap = 0;
        if (g_cx > 0) g_cx--;
        g_dirty = 1;
    } else if (ch == 9) {
        g_pending_wrap = 0;
        int next_tab = (g_cx & ~7) + 8;
        if (next_tab >= g_cols) next_tab = g_cols - 1;
        g_cx = next_tab;
        g_dirty = 1;
    } else if (ch == 13) {
        g_pending_wrap = 0;
        g_cx = 0;
        g_dirty = 1;
    } else if (ch == 10 || ch == 11 || ch == 12) {
        g_pending_wrap = 0;
        g_cx = 0;
        term_index();
        g_dirty = 1;
    } else if (ch >= 32 && ch < 127) {
        if (g_pending_wrap && g_decawm) {
            g_cx = 0;
            g_pending_wrap = 0;
            term_index();
        }
        int *buf = active_buf();
        buf[g_cy * TERM_MAX_COLS + g_cx] = pack_cell(ch, g_fg, g_bg, g_attr);
        term_mark_row(g_cy);
        if (g_cx + 1 >= g_cols) {
            if (g_decawm) g_pending_wrap = 1;
            else g_cx = g_cols - 1;
        } else {
            g_cx++;
        }
        g_dirty = 1;
    }
}

static void term_feed(const char *s, int n) {
    int i;
    for (i = 0; i < n; i++) term_feed_char(s[i]);
}

static void term_update_size(int notify_pty) {
    wm_refresh_geom(g_wid);
    int w = wm_width();
    int h = wm_height();
    int nc = sdiv(w - PAD_X * 2, CELL_W);
    int nr = sdiv(h - PAD_Y * 2, CELL_H);
    if (nc < 10) nc = 10;
    if (nc > TERM_MAX_COLS) nc = TERM_MAX_COLS;
    if (nr < 4) nr = 4;
    if (nr > TERM_MAX_ROWS) nr = TERM_MAX_ROWS;
    if (nc != g_cols || nr != g_rows) {
        g_cols = nc;
        g_rows = nr;
        if (g_scroll_bot >= g_rows || g_scroll_top >= g_scroll_bot) {
            g_scroll_top = 0;
            g_scroll_bot = g_rows - 1;
        }
        term_clamp_cursor();
        term_mark_all();
        if (notify_pty && g_master_fd >= 0) pty_set_size(g_master_fd, g_cols, g_rows);
    }
}

static int *row_ptr_for_view(int vr) {
    if (g_in_alt || g_view_off == 0) {
        return &active_buf()[vr * TERM_MAX_COLS];
    }
    int vidx = g_sb_count - g_view_off + vr;
    if (vidx < 0) return &g_scr[0];
    if (vidx < g_sb_count) {
        int slot = g_sb_head - g_sb_count + vidx;
        if (slot < 0) slot += SB_LINES;
        return &g_sb[slot * TERM_MAX_COLS];
    }
    int sr = vidx - g_sb_count;
    if (sr >= TERM_MAX_ROWS) sr = TERM_MAX_ROWS - 1;
    return &g_scr[sr * TERM_MAX_COLS];
}

static void term_draw(void) {
    wm_begin_draw(g_wid);
    if (wm_skip_draw()) {
        wm_end_draw(g_wid);
        g_dirty = 0;
        return;
    }
    int w = wm_width();
    int h = wm_height();
    int def_bg = g_palette[COL_DEF_BG];

    if (wm_needs_full_redraw()) term_mark_all();
    if (g_prev_view_off != g_view_off) term_mark_all();
    if (g_prev_cy != g_cy || g_prev_cx != g_cx) {
        term_mark_row(g_prev_cy);
        term_mark_row(g_cy);
    }

    int full = g_full_redraw;
    if (full) {
        wm_clear(def_bg);
        int rr;
        for (rr = 0; rr < g_rows; rr++) g_row_dirty[rr] = 1;
    }

    char run_txt[TERM_MAX_COLS];
    int r, c;
    for (r = 0; r < g_rows; r++) {
        if (!g_row_dirty[r]) continue;
        int py = PAD_Y + r * CELL_H;
        if (py + CELL_H > h) break;
        if (!full) wm_rect(0, py, w, CELL_H, def_bg);
        int *row = row_ptr_for_view(r);
        c = 0;
        while (c < g_cols) {
            int px0 = PAD_X + c * CELL_W;
            if (px0 + CELL_W > w) break;
            int cell = row[c];
            int ch = cell_ch(cell);
            int fgi = cell_fg(cell);
            int bgi = cell_bg(cell);
            int attr = cell_attr(cell);
            if ((attr & ATTR_BOLD) && fgi < 8) fgi += 8;
            int fg = (attr & ATTR_DIM) ? g_pal_dim[fgi] : g_palette[fgi];
            int bg = g_palette[bgi];
            if (attr & ATTR_REV) { int tmp = fg; fg = bg; bg = tmp; }
            int ul = (attr & ATTR_UL) ? 1 : 0;
            int is_cur = (g_cursor_vis && g_view_off == 0 && r == g_cy && c == g_cx);
            if (is_cur) {
                bg = rgb(100, 235, 170);
                fg = rgb(10, 14, 22);
                ul = 0;
                wm_rect(px0, py, CELL_W, CELL_H, bg);
                if (ch > 32 && ch < 127) wm_char(px0, py + 1, ch, fg, bg);
                c++;
                continue;
            }
            /* Batch consecutive cells with matching (fg, bg, ul) */
            int rlen = 0;
            int has_ink = 0;
            while (c + rlen < g_cols) {
                if (PAD_X + (c + rlen) * CELL_W + CELL_W > w) break;
                if (g_cursor_vis && g_view_off == 0 && r == g_cy && (c + rlen) == g_cx) break;
                int cc = row[c + rlen];
                int cf = cell_fg(cc);
                int cb = cell_bg(cc);
                int ca = cell_attr(cc);
                if ((ca & ATTR_BOLD) && cf < 8) cf += 8;
                int cfg = (ca & ATTR_DIM) ? g_pal_dim[cf] : g_palette[cf];
                int cbg = g_palette[cb];
                if (ca & ATTR_REV) { int tmp = cfg; cfg = cbg; cbg = tmp; }
                int cul = (ca & ATTR_UL) ? 1 : 0;
                if (cfg != fg || cbg != bg || cul != ul) break;
                int cch = cell_ch(cc);
                if (cch > 32 && cch < 127) {
                    run_txt[rlen] = cch;
                    has_ink = 1;
                } else {
                    run_txt[rlen] = ' ';
                }
                rlen++;
            }
            if (bg != def_bg) wm_rect(px0, py, rlen * CELL_W, CELL_H, bg);
            if (has_ink) wm_text_n(px0, py + 1, run_txt, rlen, fg, bg);
            if (ul) wm_rect(px0, py + 9, rlen * CELL_W, 1, fg);
            c += rlen;
        }
        g_row_dirty[r] = 0;
    }

    if (g_view_off > 0) {
        wm_rect(w - 58, 2, 56, 11, rgb(42, 74, 118));
        wm_text(w - 54, 4, "SCROLL", rgb(235, 245, 255), rgb(42, 74, 118));
    }

    wm_end_draw(g_wid);
    g_full_redraw = 0;
    g_prev_cx = g_cx;
    g_prev_cy = g_cy;
    g_prev_view_off = g_view_off;
    g_dirty = 0;
}

static void term_send_key(int k) {
    if (k == KEY_PGUP) {
        if (!g_in_alt) {
            int step = g_rows >> 1;
            if (step < 1) step = 1;
            g_view_off += step;
            if (g_view_off > g_sb_count) g_view_off = g_sb_count;
            g_dirty = 1;
        } else {
            term_put_reply("\x1b[5~");
        }
        return;
    }
    if (k == KEY_PGDN) {
        if (!g_in_alt && g_view_off > 0) {
            int step = g_rows >> 1;
            if (step < 1) step = 1;
            g_view_off -= step;
            if (g_view_off < 0) g_view_off = 0;
            g_dirty = 1;
        } else if (g_in_alt) {
            term_put_reply("\x1b[6~");
        }
        return;
    }

    if (g_view_off != 0) {
        g_view_off = 0;
        g_dirty = 1;
    }

    if (k == KEY_UP)         term_put_reply(g_decckm ? "\x1bOA" : "\x1b[A");
    else if (k == KEY_DOWN)  term_put_reply(g_decckm ? "\x1bOB" : "\x1b[B");
    else if (k == KEY_RIGHT) term_put_reply(g_decckm ? "\x1bOC" : "\x1b[C");
    else if (k == KEY_LEFT)  term_put_reply(g_decckm ? "\x1bOD" : "\x1b[D");
    else if (k == KEY_HOME)  term_put_reply("\x1b[H");
    else if (k == KEY_END)   term_put_reply("\x1b[F");
    else if (k == KEY_DELETE) term_put_reply("\x1b[3~");
    else if (k == 10 || k == 13) {
        char b = '\n';
        write(g_master_fd, &b, 1);
    } else if (k == 8 || k == 127) {
        char b = 127;
        write(g_master_fd, &b, 1);
    } else if (k == 9 || k == 27 || (k >= 1 && k <= 31) || (k >= 32 && k < 127)) {
        char b = k;
        write(g_master_fd, &b, 1);
    }
}

static int grid_contains(const char *needle) {
    int nlen = 0;
    while (needle[nlen]) nlen++;
    if (nlen == 0) return 1;
    int r, c, k;
    for (r = 0; r < g_rows; r++) {
        int off = r * TERM_MAX_COLS;
        for (c = 0; c <= g_cols - nlen; c++) {
            int ok = 1;
            for (k = 0; k < nlen; k++) {
                if (cell_ch(g_scr[off + c + k]) != needle[k]) { ok = 0; break; }
            }
            if (ok) return 1;
        }
    }
    return 0;
}

static int drain_pty(int max_bytes) {
    int total = 0;
    while (total < max_bytes) {
        int want = max_bytes - total;
        if (want > 512) want = 512;
        int n = read(g_master_fd, g_io_buf, want);
        if (n <= 0) break;
        term_feed(g_io_buf, n);
        total += n;
        if (n < want) break;
    }
    return total;
}

int main(void) {
    int demo = 0;
    int argc = sys_argc();
    if (argc > 1) {
        char *a1 = (char *)sys_argv(1);
        if (a1 && a1[0] == '-' && a1[1] == 'd' && a1[2] == 0) demo = 1;
    }

    init_palette();
    g_scr = gfx_slot_alloc(TERM_GRID_SZ);
    g_alt = gfx_slot_alloc(TERM_GRID_SZ);
    g_sb  = gfx_slot_alloc(SB_SZ);
    if (!g_scr || !g_alt || !g_sb) return 1;
    g_cols = 77;
    g_rows = 24;
    g_master_fd = -1;

    g_wid = wm_create("Terminal", 620, 280);
    if (g_wid < 0) return 1;

    term_update_size(0);
    term_reset_state();

    int pfd[2];
    if (openpty(pfd) < 0) {
        term_feed("term: openpty failed\r\n", 22);
        term_draw();
        if (demo) { wm_destroy(g_wid); return 1; }
        wm_wait_event(g_wid);
        wm_destroy(g_wid);
        return 1;
    }
    g_master_fd = pfd[0];
    int slave_fd = pfd[1];
    pty_set_size(g_master_fd, g_cols, g_rows);

    char *av[12];
    int n_av = 0;
    if (!demo && argc > 1) {
        int i;
        for (i = 1; i < argc && n_av < 11; i++) {
            av[n_av++] = (char *)sys_argv(i);
        }
    } else {
        av[n_av++] = "/bin/sh";
        av[n_av++] = "-i";
    }
    av[n_av] = (char *)0;

    int s_in  = dup(0);
    int s_out = dup(1);
    int s_err = dup(2);
    dup2(slave_fd, 0);
    dup2(slave_fd, 1);
    dup2(slave_fd, 2);
    close(slave_fd);

    int sh_pid = spawn(av[0], av, SPAWN_PREEMPT | SPAWN_NOWAIT);

    dup2(s_in, 0);
    dup2(s_out, 1);
    dup2(s_err, 2);
    close(s_in);
    close(s_out);
    close(s_err);

    if (sh_pid < 0) {
        close(g_master_fd);
        g_master_fd = -1;
        term_feed("term: spawn failed\r\n", 20);
        term_draw();
        wm_destroy(g_wid);
        return 1;
    }

    if (demo) {
        const char *script = "uname\nlshw\nexit\n";
        int slen = 0;
        while (script[slen]) slen++;
        write(g_master_fd, script, slen);

        int t0 = ticks();
        int idle = 0;
        while (idle < 50000000) {
            int got = drain_pty(4096);
            int av_st = pty_avail(g_master_fd);
            if (got == 0 && av_st < 0) break;
            if ((ticks() - t0) > 25000000) break;
            if (got == 0) sched_yield();
            idle++;
        }
        term_draw();
        close(g_master_fd);
        g_master_fd = -1;
        int st = 0;
        waitpid(sh_pid, &st, 0);
        int ok = grid_contains("MAYNIX");
        wm_destroy(g_wid);
        if (ok) {
            puts("term: windowed <libc/wm.h> demo frame OK\n");
            return 0;
        }
        puts("term: demo did not receive MAYNIX output\n");
        return 1;
    }

    term_draw();

    while (1) {
        int ev;
        int had_ev = 0;
        while ((ev = wm_poll_event(g_wid)) != WM_EV_NONE) {
            had_ev = 1;
            int et = ev_type(ev);
            if (et == WM_EV_CLOSE) goto done;
            if (et == WM_EV_REDRAW) {
                term_update_size(1);
                term_mark_all();
                g_dirty = 1;
            } else if (et == WM_EV_KEY) {
                term_send_key(ev_key(ev));
            }
        }

        int got = drain_pty(4096);
        if (g_dirty) term_draw();
        if (pty_avail(g_master_fd) < 0) break;
        if (!had_ev && got == 0) sched_yield();
    }

done:
    if (g_master_fd >= 0) {
        close(g_master_fd);
        g_master_fd = -1;
    }
    int st = 0;
    int t0 = ticks();
    int reaped = 0;
    while ((ticks() - t0) < 2000000) {
        if (waitpid(sh_pid, &st, WNOHANG) != 0) { reaped = 1; break; }
    }
    if (!reaped) {
        kill(sh_pid, 9);
        waitpid(sh_pid, &st, 0);
    }
    wm_destroy(g_wid);
    return 0;
}
