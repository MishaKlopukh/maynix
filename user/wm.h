#ifndef MAYNIX_WM_H
#define MAYNIX_WM_H

#include "../include/maynix/hw.h"
#include "../kernel/vmm.h"
#include "../kernel/io.h"
#include "../kernel/fs.h"
#include "../drivers/fb.h"
#include "../drivers/smp.h"
#include "../drivers/math_hw.h"
#include "coreutils.h"

/* ============================================================================
 * MAYNIX 1.0 Graphical Window Manager (`wm`) + 5 Desktop Apps
 *   - Win 0: Terminal (sh)  — Interactive Unix shell with live keyboard I/O
 *   - Win 1: SysMon         — Live SMP map, HW FPU, and Preempt monitor
 *   - Win 2: MemMap         — Interactive MAYN32 16x4Kw banked memory viewer
 *   - Win 3: Calc           — GUI Calculator (4x4 keypad + HW Divider Tile 0x600)
 *   - Win 4: Files          — Interactive MFS2 File Browser (open dirs, cat, exec!)
 * ============================================================================ */

#define WM_MAX_WINS 5

int g_wm_vis[WM_MAX_WINS];
int g_wm_x[WM_MAX_WINS];
int g_wm_y[WM_MAX_WINS];
int g_wm_w[WM_MAX_WINS];
int g_wm_h[WM_MAX_WINS];
int g_wm_z[WM_MAX_WINS];

int g_wm_mx;
int g_wm_my;
int g_wm_drag_id;
int g_wm_drag_ox;
int g_wm_drag_oy;

/* Terminal emulator state */
char g_term_in[48];
int  g_term_in_len;

/* SysMon state */
int  g_wm_sys_val;
char g_wm_sys_msg[24];
int  g_wm_last_bank;

/* Calculator state */
int g_calc_acc;
int g_calc_cur;
int g_calc_op;    /* 0=none, 1=+, 2=-, 3=*, 4=/ */
int g_calc_fresh;

/* File Browser state */
int g_fb_dir;
int g_fb_inos[10];
int g_fb_count;

static void sh_exec_line_in_term(const char *line);

static void wm_focus(int id) {
    int i, pos = -1;
    for (i = 0; i < WM_MAX_WINS; i++) {
        if (g_wm_z[i] == id) { pos = i; break; }
    }
    if (pos < 0) return;
    for (i = pos; i < WM_MAX_WINS - 1; i++) g_wm_z[i] = g_wm_z[i + 1];
    g_wm_z[WM_MAX_WINS - 1] = id;
    g_wm_vis[id] = 1;
}

static int wm_top_win(void) {
    int i;
    for (i = WM_MAX_WINS - 1; i >= 0; i--) {
        if (g_wm_vis[g_wm_z[i]]) return g_wm_z[i];
    }
    return -1;
}

static void wm_draw_frame(int id, const char *title, int focused) {
    int x = g_wm_x[id], y = g_wm_y[id], w = g_wm_w[id], h = g_wm_h[id];
    int border = focused ? drv_rgb(80, 185, 255) : drv_rgb(56, 72, 98);
    int tbar   = focused ? drv_rgb(32, 86, 158)  : drv_rgb(34, 44, 64);
    int body   = drv_rgb(16, 22, 34);
    int fg     = drv_rgb(240, 246, 255);
    int closec = drv_rgb(185, 55, 65);

    drv_fb_rect(x, y, w, h, border);
    drv_fb_rect(x + 1, y + 1, w - 2, 11, tbar);
    drv_fb_rect(x + 1, y + 12, w - 2, h - 13, body);
    drv_fb_text(x + 4, y + 3, title, fg, tbar);
    drv_fb_rect(x + w - 12, y + 2, 10, 9, closec);
    drv_fb_char(x + w - 11, y + 2, 'x', fg, closec);
}

static void wm_draw_terminal(int focused) {
    int x = g_wm_x[0], y = g_wm_y[0];
    wm_draw_frame(0, "Terminal (sh)", focused);
    int tbg = drv_rgb(10, 14, 22);
    int tfg = drv_rgb(120, 245, 165);
    int pfg = drv_rgb(255, 220, 100);
    drv_fb_rect(x + 2, y + 13, g_wm_w[0] - 4, g_wm_h[0] - 15, tbg);

    int r, c;
    for (r = 0; r < TERM_ROWS; r++) {
        int py = y + 15 + r * 9;
        for (c = 0; c < TERM_COLS; c++) {
            int ch = g_term_buf[r * TERM_COLS + c];
            if (ch > 32) drv_fb_char(x + 4 + c * 8, py, ch, tfg, tbg);
        }
    }
    int iy = y + 15 + TERM_ROWS * 9 + 2;
    drv_fb_text(x + 4, iy, "# ", pfg, tbg);
    int maxc = TERM_COLS - 3;
    int start = (g_term_in_len > maxc) ? (g_term_in_len - maxc) : 0;
    int i;
    for (i = start; i < g_term_in_len; i++) {
        drv_fb_char(x + 20 + (i - start) * 8, iy, g_term_in[i], drv_rgb(255, 255, 255), tbg);
    }
    if (focused) {
        int cx = x + 20 + (g_term_in_len - start) * 8;
        if (cx < x + g_wm_w[0] - 10) drv_fb_rect(cx, iy, 6, 8, pfg);
    }
}

static void wm_draw_sysmon(int focused) {
    int x = g_wm_x[1], y = g_wm_y[1];
    wm_draw_frame(1, "SysMon", focused);
    int bg = drv_rgb(16, 22, 34);
    int fg = drv_rgb(230, 240, 255);
    int grn = drv_rgb(95, 240, 165);
    int btn = drv_rgb(44, 72, 118);

    drv_fb_text(x + 6, y + 16, hw_is_64bit() ? "ARCH: MAYN64" : "ARCH: MAYN32", grn, bg);
    drv_fb_text(x + 6, y + 28, "CPUS:", fg, bg);
    gui_draw_num(x + 50, y + 28, hw_core_count(), drv_rgb(255, 220, 95), bg);

    drv_fb_rect(x + 6,  y + 42, 42, 16, btn); drv_fb_text(x + 12, y + 46, "SMP", fg, btn);
    drv_fb_rect(x + 52, y + 42, 42, 16, btn); drv_fb_text(x + 58, y + 46, "FPU", fg, btn);
    drv_fb_rect(x + 98, y + 42, 42, 16, btn); drv_fb_text(x + 102, y + 46, "SCH", fg, btn);

    drv_fb_text(x + 6, y + 64, g_wm_sys_msg, grn, bg);
    drv_fb_text(x + 6, y + 76, "RES=", fg, bg);
    gui_draw_num(x + 40, y + 76, g_wm_sys_val, drv_rgb(255, 220, 95), bg);
}

static void wm_draw_memmap(int focused) {
    int x = g_wm_x[2], y = g_wm_y[2];
    wm_draw_frame(2, "MemMap (16x4Kw)", focused);
    int bg = drv_rgb(16, 22, 34);
    int fg = drv_rgb(230, 240, 255);
    int btn = drv_rgb(44, 72, 118);

    int b;
    for (b = 0; b < VMM_NUM_BANKS; b++) {
        int col = drv_rgb(60, 165, 95);
        if (g_bank_owner[b] == -2) col = drv_rgb(215, 85, 80);
        else if (g_bank_owner[b] == -1) col = drv_rgb(70, 140, 230);
        else if (g_bank_owner[b] > 0) col = drv_rgb(240, 190, 60);
        drv_fb_rect(x + 6 + (b & 7) * 18, y + 18 + (b >> 3) * 14, 14, 10, col);
    }
    drv_fb_rect(x + 6,  y + 50, 64, 16, btn); drv_fb_text(x + 12, y + 54, "+BANK", fg, btn);
    drv_fb_rect(x + 76, y + 50, 64, 16, btn); drv_fb_text(x + 82, y + 54, "-BANK", fg, btn);
    drv_fb_text(x + 6, y + 72, "K:Rd F:Bl .:Gn U:Yl", fg, bg);
}

/* ---- App 3: GUI Calculator ---- */
static void calc_apply(void) {
    if (g_calc_op == 1)      g_calc_cur = g_calc_acc + g_calc_cur;
    else if (g_calc_op == 2) g_calc_cur = g_calc_acc - g_calc_cur;
    else if (g_calc_op == 3) g_calc_cur = g_calc_acc * g_calc_cur;
    else if (g_calc_op == 4) g_calc_cur = (g_calc_cur != 0) ? drv_sdiv(g_calc_acc, g_calc_cur) : 0;
    g_calc_op = 0;
    g_calc_fresh = 1;
}

static void calc_key(int ch) {
    if (ch >= '0' && ch <= '9') {
        if (g_calc_fresh) { g_calc_cur = 0; g_calc_fresh = 0; }
        g_calc_cur = g_calc_cur * 10 + (ch - '0');
    } else if (ch == 'C' || ch == 'c') {
        g_calc_acc = 0; g_calc_cur = 0; g_calc_op = 0; g_calc_fresh = 0;
    } else if (ch == '+' || ch == '-' || ch == '*' || ch == '/') {
        if (g_calc_op != 0 && !g_calc_fresh) calc_apply();
        g_calc_acc = g_calc_cur;
        g_calc_op = (ch == '+') ? 1 : (ch == '-' ? 2 : (ch == '*' ? 3 : 4));
        g_calc_fresh = 1;
    } else if (ch == '=' || ch == '\r' || ch == '\n') {
        calc_apply();
    }
}

static void wm_draw_calc(int focused) {
    int x = g_wm_x[3], y = g_wm_y[3];
    wm_draw_frame(3, "Calc", focused);
    int lcd = drv_rgb(12, 26, 20);
    int fg  = drv_rgb(240, 246, 255);
    int grn = drv_rgb(110, 255, 160);
    int kbg = drv_rgb(40, 56, 86);
    int obg = drv_rgb(56, 92, 152);
    int cbg = drv_rgb(155, 52, 60);

    /* LCD display */
    drv_fb_rect(x + 6, y + 16, 102, 18, lcd);
    gui_draw_num(x + 10, y + 21, g_calc_cur, grn, lcd);
    if (g_calc_op) {
        int opc = (g_calc_op == 1) ? '+' : (g_calc_op == 2 ? '-' : (g_calc_op == 3 ? '*' : '/'));
        drv_fb_char(x + 96, y + 21, opc, drv_rgb(255, 220, 95), lcd);
    }

    const char *keys = "789/456*123-C0=+";
    int r, c;
    for (r = 0; r < 4; r++) {
        for (c = 0; c < 4; c++) {
            int ch = keys[r * 4 + c];
            int bx = x + 6 + c * 26;
            int by = y + 38 + r * 21;
            int bgc = (c == 3 || ch == '=') ? obg : (ch == 'C' ? cbg : kbg);
            drv_fb_rect(bx, by, 23, 18, bgc);
            drv_fb_char(bx + 8, by + 5, ch, fg, bgc);
        }
    }
}

/* ---- App 4: GUI File Browser ---- */
static void fb_scan_dir(void) {
    g_fb_count = 0;
    int i;
    for (i = 1; i < MFS_MAX_INODES && g_fb_count < 10; i++) {
        if (g_inodes[i].used && g_inodes[i].parent == g_fb_dir) {
            g_fb_inos[g_fb_count++] = i;
        }
    }
}

static void wm_draw_files(int focused) {
    int x = g_wm_x[4], y = g_wm_y[4];
    wm_draw_frame(4, "Files (MFS2)", focused);
    int bg  = drv_rgb(16, 22, 34);
    int bar = drv_rgb(26, 38, 58);
    int fg  = drv_rgb(235, 242, 255);
    int btn = drv_rgb(48, 78, 128);

    char pstr[48];
    mfs_pwd_str(g_fb_dir, pstr);
    drv_fb_rect(x + 2, y + 13, g_wm_w[4] - 4, 13, bar);
    drv_fb_text(x + 5, y + 16, pstr, drv_rgb(255, 220, 95), bar);
    drv_fb_rect(x + g_wm_w[4] - 26, y + 14, 22, 11, btn);
    drv_fb_text(x + g_wm_w[4] - 23, y + 16, "..", fg, btn);

    fb_scan_dir();
    int i;
    for (i = 0; i < g_fb_count; i++) {
        int ino = g_fb_inos[i];
        int ry = y + 29 + i * 10;
        int t = g_inodes[ino].type;
        int tc = drv_rgb(110, 240, 155);
        int ch = '-';
        if (t == FT_DIR)      { tc = drv_rgb(100, 180, 255); ch = 'D'; }
        else if (t == FT_BIN) { tc = drv_rgb(255, 210, 85);  ch = 'X'; }
        else if (t == FT_DEV) { tc = drv_rgb(200, 140, 255); ch = 'C'; }
        drv_fb_char(x + 6, ry, ch, tc, bg);
        drv_fb_text(x + 18, ry, g_inodes[ino].name, fg, bg);
        if (t != FT_DIR) gui_draw_num(x + 126, ry, g_inodes[ino].size, tc, bg);
    }
}

static void wm_render(void) {
    int desk = drv_rgb(14, 24, 40);
    int bar  = drv_rgb(24, 38, 62);
    int fg   = drv_rgb(240, 246, 255);
    int act  = drv_rgb(46, 102, 178);
    int inact = drv_rgb(36, 52, 78);

    drv_fb_clear(desk);
    drv_fb_rect(0, 0, 256, 13, bar);
    drv_fb_text(3, 3, "MX", drv_rgb(95, 245, 165), bar);

    int top = wm_top_win();
    int c0 = (top == 0 && g_wm_vis[0]) ? act : inact;
    int c1 = (top == 1 && g_wm_vis[1]) ? act : inact;
    int c2 = (top == 2 && g_wm_vis[2]) ? act : inact;
    int c3 = (top == 3 && g_wm_vis[3]) ? act : inact;
    int c4 = (top == 4 && g_wm_vis[4]) ? act : inact;

    drv_fb_rect(22,  1, 34, 11, c0); drv_fb_text(27,  3, "TRM", fg, c0);
    drv_fb_rect(59,  1, 34, 11, c1); drv_fb_text(64,  3, "SYS", fg, c1);
    drv_fb_rect(96,  1, 34, 11, c2); drv_fb_text(101, 3, "MEM", fg, c2);
    drv_fb_rect(133, 1, 34, 11, c3); drv_fb_text(138, 3, "CLC", fg, c3);
    drv_fb_rect(170, 1, 34, 11, c4); drv_fb_text(175, 3, "FLS", fg, c4);
    drv_fb_rect(220, 1, 34, 11, drv_rgb(155, 44, 56));
    drv_fb_text(224, 3, "END", fg, drv_rgb(155, 44, 56));

    int i;
    for (i = 0; i < WM_MAX_WINS; i++) {
        int id = g_wm_z[i];
        if (!g_wm_vis[id]) continue;
        int foc = (id == top);
        if (id == 0) wm_draw_terminal(foc);
        else if (id == 1) wm_draw_sysmon(foc);
        else if (id == 2) wm_draw_memmap(foc);
        else if (id == 3) wm_draw_calc(foc);
        else if (id == 4) wm_draw_files(foc);
    }

    int mx = g_wm_mx, my = g_wm_my;
    if (mx < 0) mx = 0; if (mx > 250) mx = 250;
    if (my < 0) my = 0; if (my > 186) my = 186;
    drv_fb_rect(mx, my, 2, 6, drv_rgb(255, 255, 255));
    drv_fb_rect(mx, my, 6, 2, drv_rgb(255, 255, 255));
    drv_fb_rect(mx + 2, my + 2, 3, 3, drv_rgb(255, 220, 90));

    drv_fb_present();
}

static void wm_init_state(void) {
    g_wm_vis[0] = 1; g_wm_x[0] = 4;   g_wm_y[0] = 18; g_wm_w[0] = 218; g_wm_h[0] = 128;
    g_wm_vis[1] = 0; g_wm_x[1] = 104; g_wm_y[1] = 92; g_wm_w[1] = 146; g_wm_h[1] = 92;
    g_wm_vis[2] = 0; g_wm_x[2] = 96;  g_wm_y[2] = 26; g_wm_w[2] = 154; g_wm_h[2] = 88;
    g_wm_vis[3] = 1; g_wm_x[3] = 138; g_wm_y[3] = 60; g_wm_w[3] = 114; g_wm_h[3] = 126;
    g_wm_vis[4] = 0; g_wm_x[4] = 82;  g_wm_y[4] = 32; g_wm_w[4] = 166; g_wm_h[4] = 132;

    g_wm_z[0] = 4; g_wm_z[1] = 2; g_wm_z[2] = 1; g_wm_z[3] = 3; g_wm_z[4] = 0;
    g_wm_mx = 128; g_wm_my = 96;
    g_wm_drag_id = -1;
    g_term_in_len = 0; g_term_in[0] = 0;
    g_wm_sys_val = 0; k_strncpy(g_wm_sys_msg, "Ready", 24);
    g_wm_last_bank = -1;
    g_calc_acc = 0; g_calc_cur = 0; g_calc_op = 0; g_calc_fresh = 0;
    g_fb_dir = 0;

    term_clear();
    int saved_out = g_out_mode;
    g_out_mode = IO_TERM;
    k_puts("MAYNIX 1.0 Desktop\n");
    k_puts("Apps: TRM SYS MEM CLC FLS\n");
    g_out_mode = saved_out;
}

static int cmd_wm(int interactive) {
    wm_init_state();

    if (!interactive) {
        sh_exec_line_in_term("uname");
        sh_exec_line_in_term("ls /src");
        wm_render();
        k_puts("wm: composited desktop + terminal + calc + files\n");
        return 0;
    }

    wm_render();
    while (1) {
        vmm_map_win(GFX_WIN, TILE_PS2, 0);
        int ev = peek(GFX_WIN_BASE + 2);
        int etype = (ev >> 24) & 255;

        if (etype == 6) break; /* EV_QUIT */

        if (etype == 5) { /* EV_MOUSE_MOVE */
            g_wm_mx = ev & 255;
            g_wm_my = (ev >> 8) & 255;
            if (g_wm_drag_id >= 0) {
                int nx = g_wm_mx - g_wm_drag_ox;
                int ny = g_wm_my - g_wm_drag_oy;
                if (nx < 0) nx = 0;
                if (ny < 14) ny = 14;
                if (nx + g_wm_w[g_wm_drag_id] > 256) nx = 256 - g_wm_w[g_wm_drag_id];
                if (ny + g_wm_h[g_wm_drag_id] > 192) ny = 192 - g_wm_h[g_wm_drag_id];
                g_wm_x[g_wm_drag_id] = nx;
                g_wm_y[g_wm_drag_id] = ny;
            }
            wm_render();
            continue;
        }

        if (etype == 4) { g_wm_drag_id = -1; continue; }

        if (etype == 3) { /* EV_MOUSE_DOWN */
            int mx = ev & 255;
            int my = (ev >> 8) & 255;
            g_wm_mx = mx; g_wm_my = my;

            if (my < 13) {
                if (mx >= 22 && mx < 56)        wm_focus(0);
                else if (mx >= 59 && mx < 93)   wm_focus(1);
                else if (mx >= 96 && mx < 130)  wm_focus(2);
                else if (mx >= 133 && mx < 167) wm_focus(3);
                else if (mx >= 170 && mx < 204) wm_focus(4);
                else if (mx >= 220) break;
                wm_render();
                continue;
            }

            int i, hit = -1;
            for (i = WM_MAX_WINS - 1; i >= 0; i--) {
                int id = g_wm_z[i];
                if (!g_wm_vis[id]) continue;
                if (mx >= g_wm_x[id] && mx < g_wm_x[id] + g_wm_w[id] &&
                    my >= g_wm_y[id] && my < g_wm_y[id] + g_wm_h[id]) {
                    hit = id; break;
                }
            }
            if (hit >= 0) {
                wm_focus(hit);
                int wx = g_wm_x[hit], wy = g_wm_y[hit], ww = g_wm_w[hit];
                if (my < wy + 12 && mx >= wx + ww - 13) {
                    g_wm_vis[hit] = 0;
                } else if (my < wy + 12) {
                    g_wm_drag_id = hit;
                    g_wm_drag_ox = mx - wx;
                    g_wm_drag_oy = my - wy;
                } else if (hit == 1 && my >= wy + 42 && my <= wy + 58) {
                    if (mx >= wx + 6 && mx < wx + 48) {
                        int cm = 0;
                        g_wm_sys_val = drv_smp_parallel_map(6, 3, &cm);
                        k_strncpy(g_wm_sys_msg, "SMP 6-job map OK", 24);
                    } else if (mx >= wx + 52 && mx < wx + 94) {
                        int fa = drv_fpu_itof(10), fb = drv_fpu_itof(4);
                        int fc = drv_fpu_itof(6),  fd = drv_fpu_itof(2);
                        g_wm_sys_val = drv_fpu_ftoi(drv_fpu_div(drv_fpu_mul(drv_fpu_add(fa, fb), fc), fd));
                        k_strncpy(g_wm_sys_msg, "HW FPU OK", 24);
                    } else if (mx >= wx + 98 && mx < wx + 140) {
                        g_mx_a = 0; g_mx_b = 0; g_mx_last = 0; g_mx_interleaves = 0;
                        proc_init();
                        proc_spawn("alpha", fn_addr(mx_task_alpha));
                        proc_spawn("beta",  fn_addr(mx_task_beta));
                        proc_run_preempt(400);
                        g_wm_sys_val = g_mx_interleaves;
                        k_strncpy(g_wm_sys_msg, "Preempt done", 24);
                    }
                } else if (hit == 2 && my >= wy + 50 && my <= wy + 66) {
                    if (mx >= wx + 6 && mx < wx + 70) {
                        int nb = vmm_bank_alloc(2);
                        if (nb >= 0) g_wm_last_bank = nb;
                    } else if (mx >= wx + 76 && mx < wx + 140) {
                        int b;
                        for (b = VMM_NUM_BANKS - 1; b >= VMM_USER_FIRST; b--) {
                            if (g_bank_owner[b] > 0) { vmm_bank_free(b); break; }
                        }
                    }
                } else if (hit == 3 && my >= wy + 38 && my < wy + 122 && mx >= wx + 6 && mx < wx + 110) {
                    /* Calc 4x4 keypad */
                    int kc = (mx - (wx + 6)) / 26;
                    int kr = (my - (wy + 38)) / 21;
                    if (kc >= 0 && kc < 4 && kr >= 0 && kr < 4) {
                        const char *keys = "789/456*123-C0=+";
                        calc_key(keys[kr * 4 + kc]);
                    }
                } else if (hit == 4) {
                    /* Files Browser clicks */
                    if (my >= wy + 14 && my <= wy + 25 && mx >= wx + ww - 26) {
                        g_fb_dir = g_inodes[g_fb_dir].parent;
                    } else if (my >= wy + 29) {
                        int row = (my - (wy + 29)) / 10;
                        if (row >= 0 && row < g_fb_count) {
                            int ino = g_fb_inos[row];
                            if (g_inodes[ino].type == FT_DIR) {
                                g_fb_dir = ino;
                            } else {
                                char fullp[64];
                                mfs_pwd_str(g_fb_dir, fullp);
                                int flen = k_strlen(fullp);
                                if (flen > 1 && flen < 62) fullp[flen++] = '/';
                                int j = 0;
                                while (g_inodes[ino].name[j] && flen < 62) fullp[flen++] = g_inodes[ino].name[j++];
                                fullp[flen] = 0;
                                if (g_inodes[ino].type == FT_BIN) {
                                    sh_exec_line_in_term(fullp);
                                    wm_focus(0);
                                } else if (g_inodes[ino].type == FT_FILE) {
                                    char cmdb[80];
                                    k_strcpy(cmdb, "cat ");
                                    int k = 4, m = 0;
                                    while (fullp[m] && k < 78) cmdb[k++] = fullp[m++];
                                    cmdb[k] = 0;
                                    sh_exec_line_in_term(cmdb);
                                    wm_focus(0);
                                }
                            }
                        }
                    }
                }
            }
            wm_render();
            continue;
        }

        if (etype == 1) { /* EV_KEY_DOWN */
            int key = ev & 255;
            if (key == 27) break;
            int top = wm_top_win();
            if (top == 3 && g_wm_vis[3]) {
                calc_key(key);
                wm_render();
            } else if (top == 0 && g_wm_vis[0]) {
                if (key == '\r' || key == '\n') {
                    g_term_in[g_term_in_len] = 0;
                    int saved_out = g_out_mode;
                    g_out_mode = IO_TERM;
                    k_puts("# "); k_puts(g_term_in); k_putc('\n');
                    g_out_mode = saved_out;
                    if (k_strcmp(g_term_in, "clear") == 0) term_clear();
                    else if (k_strcmp(g_term_in, "exit") == 0) g_wm_vis[0] = 0;
                    else if (g_term_in_len > 0) sh_exec_line_in_term(g_term_in);
                    g_term_in_len = 0; g_term_in[0] = 0;
                } else if (key == 8 || key == 127) {
                    if (g_term_in_len > 0) g_term_in[--g_term_in_len] = 0;
                } else if (key >= 32 && key <= 126 && g_term_in_len < 46) {
                    g_term_in[g_term_in_len++] = key;
                    g_term_in[g_term_in_len] = 0;
                }
                wm_render();
            }
        }
    }
    return 0;
}

#endif
