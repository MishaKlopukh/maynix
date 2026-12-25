#ifndef MAYNIX_WM_H
#define MAYNIX_WM_H

#include "../include/maynix/hw.h"
#include "../kernel/vmm.h"
#include "../kernel/io.h"
#include "../drivers/fb.h"
#include "../drivers/smp.h"
#include "../drivers/math_hw.h"
#include "coreutils.h"

/* ============================================================================
 * MAYNIX 1.0 Graphical Window Manager (`wm`) & Terminal Emulator App
 *
 *   - 256x192 framebuffer (3x scaled to 768x576 in SDL2)
 *   - Top taskbar with app launchers ([TERM], [SYS], [MEM]) and [QUIT]
 *   - Z-ordered, focusable, closeable, drag-to-move windows (3 concurrent apps):
 *       Win 0: Terminal Emulator (full MAYNIX `sh` shell with live keyboard I/O)
 *       Win 1: SysMon (SMP map, Preempt scheduler, HW FPU live monitor)
 *       Win 2: MemMap (Interactive MAYN32 16x4Kw banked memory visualizer)
 *   - Software mouse cursor composited on top
 * ============================================================================ */

#define WM_MAX_WINS 3

int g_wm_vis[WM_MAX_WINS];
int g_wm_x[WM_MAX_WINS];
int g_wm_y[WM_MAX_WINS];
int g_wm_w[WM_MAX_WINS];
int g_wm_h[WM_MAX_WINS];
int g_wm_z[WM_MAX_WINS]; /* z-order: z[0]=bottom .. z[2]=top (focused) */

int g_wm_mx;
int g_wm_my;
int g_wm_drag_id;
int g_wm_drag_ox;
int g_wm_drag_oy;

/* Terminal emulator live input line */
char g_term_in[48];
int  g_term_in_len;
int  g_wm_sys_val;
char g_wm_sys_msg[24];
int  g_wm_last_bank;

/* Forward declaration into sh.h */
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
    int x = g_wm_x[id];
    int y = g_wm_y[id];
    int w = g_wm_w[id];
    int h = g_wm_h[id];

    int border = focused ? drv_rgb(80, 180, 255) : drv_rgb(56, 72, 98);
    int tbar   = focused ? drv_rgb(32, 86, 158)  : drv_rgb(34, 44, 64);
    int body   = drv_rgb(16, 22, 34);
    int fg     = drv_rgb(240, 246, 255);
    int closec = drv_rgb(185, 55, 65);

    /* Outer border & titlebar */
    drv_fb_rect(x, y, w, h, border);
    drv_fb_rect(x + 1, y + 1, w - 2, 11, tbar);
    drv_fb_rect(x + 1, y + 12, w - 2, h - 13, body);
    drv_fb_text(x + 4, y + 3, title, fg, tbar);

    /* Close button [x] at top-right of titlebar */
    drv_fb_rect(x + w - 12, y + 2, 10, 9, closec);
    drv_fb_char(x + w - 11, y + 2, 'x', fg, closec);
}

static void wm_draw_terminal(int focused) {
    int x = g_wm_x[0];
    int y = g_wm_y[0];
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

    /* Live command input line at bottom of terminal */
    int iy = y + 15 + TERM_ROWS * 9 + 2;
    drv_fb_text(x + 4, iy, "# ", pfg, tbg);
    int maxc = TERM_COLS - 3;
    int start = (g_term_in_len > maxc) ? (g_term_in_len - maxc) : 0;
    int i;
    for (i = start; i < g_term_in_len; i++) {
        drv_fb_char(x + 20 + (i - start) * 8, iy, g_term_in[i], drv_rgb(255, 255, 255), tbg);
    }
    /* Block cursor */
    if (focused) {
        int cx = x + 20 + (g_term_in_len - start) * 8;
        if (cx < x + g_wm_w[0] - 10) drv_fb_rect(cx, iy, 6, 8, pfg);
    }
}

static void wm_draw_sysmon(int focused) {
    int x = g_wm_x[1];
    int y = g_wm_y[1];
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
    int x = g_wm_x[2];
    int y = g_wm_y[2];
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
        int bx = x + 6 + (b & 7) * 18;
        int by = y + 18 + (b >> 3) * 14;
        drv_fb_rect(bx, by, 14, 10, col);
    }

    drv_fb_rect(x + 6,  y + 50, 64, 16, btn); drv_fb_text(x + 12, y + 54, "+BANK", fg, btn);
    drv_fb_rect(x + 76, y + 50, 64, 16, btn); drv_fb_text(x + 82, y + 54, "-BANK", fg, btn);
    drv_fb_text(x + 6, y + 72, "K:Rd F:Bl .:Gn U:Yl", fg, bg);
}

static void wm_render(void) {
    int desk = drv_rgb(14, 24, 40);
    int bar  = drv_rgb(24, 38, 62);
    int fg   = drv_rgb(240, 246, 255);
    int act  = drv_rgb(46, 102, 178);
    int inact = drv_rgb(36, 52, 78);

    /* Desktop background + Top Taskbar */
    drv_fb_clear(desk);
    drv_fb_rect(0, 0, 256, 13, bar);
    drv_fb_text(3, 3, "MX", drv_rgb(95, 245, 165), bar);

    int top = wm_top_win();
    drv_fb_rect(24,  1, 44, 11, (top == 0 && g_wm_vis[0]) ? act : inact);
    drv_fb_text(28,  3, "TERM", fg, (top == 0 && g_wm_vis[0]) ? act : inact);

    drv_fb_rect(72,  1, 38, 11, (top == 1 && g_wm_vis[1]) ? act : inact);
    drv_fb_text(78,  3, "SYS", fg, (top == 1 && g_wm_vis[1]) ? act : inact);

    drv_fb_rect(114, 1, 38, 11, (top == 2 && g_wm_vis[2]) ? act : inact);
    drv_fb_text(120, 3, "MEM", fg, (top == 2 && g_wm_vis[2]) ? act : inact);

    drv_fb_rect(220, 1, 34, 11, drv_rgb(155, 44, 56));
    drv_fb_text(224, 3, "END", fg, drv_rgb(155, 44, 56));

    /* Composite visible windows back-to-front */
    int i;
    for (i = 0; i < WM_MAX_WINS; i++) {
        int id = g_wm_z[i];
        if (!g_wm_vis[id]) continue;
        int foc = (id == top);
        if (id == 0) wm_draw_terminal(foc);
        else if (id == 1) wm_draw_sysmon(foc);
        else if (id == 2) wm_draw_memmap(foc);
    }

    /* Software mouse cursor */
    int mx = g_wm_mx;
    int my = g_wm_my;
    if (mx < 0) mx = 0;
    if (mx > 250) mx = 250;
    if (my < 0) my = 0;
    if (my > 186) my = 186;
    drv_fb_rect(mx, my, 2, 6, drv_rgb(255, 255, 255));
    drv_fb_rect(mx, my, 6, 2, drv_rgb(255, 255, 255));
    drv_fb_rect(mx + 2, my + 2, 3, 3, drv_rgb(255, 220, 90));

    drv_fb_present();
}

static void wm_init_state(void) {
    /* Win 0: Terminal Emulator */
    g_wm_vis[0] = 1; g_wm_x[0] = 6;   g_wm_y[0] = 18; g_wm_w[0] = 218; g_wm_h[0] = 128;
    /* Win 1: SysMon */
    g_wm_vis[1] = 1; g_wm_x[1] = 104; g_wm_y[1] = 92; g_wm_w[1] = 146; g_wm_h[1] = 92;
    /* Win 2: MemMap (starts minimized, click MEM in taskbar to open) */
    g_wm_vis[2] = 0; g_wm_x[2] = 96;  g_wm_y[2] = 26; g_wm_w[2] = 154; g_wm_h[2] = 88;

    g_wm_z[0] = 2; g_wm_z[1] = 1; g_wm_z[2] = 0; /* Terminal on top & focused */
    g_wm_mx = 128; g_wm_my = 96;
    g_wm_drag_id = -1;
    g_term_in_len = 0;
    g_term_in[0] = 0;
    g_wm_sys_val = 0;
    k_strncpy(g_wm_sys_msg, "Ready", 24);
    g_wm_last_bank = -1;

    term_clear();
    int saved_out = g_out_mode;
    g_out_mode = IO_TERM;
    k_puts("MAYNIX 1.0 Terminal\n");
    k_puts("Type help, ls, fib, lsmem\n");
    g_out_mode = saved_out;
}

static int cmd_wm(int interactive) {
    wm_init_state();

    if (!interactive) {
        /* Headless test mode: run a shell command inside Terminal & render frame */
        sh_exec_line_in_term("uname");
        sh_exec_line_in_term("ls /bin");
        wm_render();
        k_puts("wm: composited desktop + terminal frame\n");
        return 0;
    }

    wm_render();
    while (1) {
        vmm_map_win(GFX_WIN, TILE_PS2, 0);
        int ev = peek(GFX_WIN_BASE + 2); /* blocking event pop */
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

        if (etype == 4) { /* EV_MOUSE_UP */
            g_wm_drag_id = -1;
            continue;
        }

        if (etype == 3) { /* EV_MOUSE_DOWN */
            int mx = ev & 255;
            int my = (ev >> 8) & 255;
            g_wm_mx = mx; g_wm_my = my;

            /* Top taskbar hit test */
            if (my < 13) {
                if (mx >= 24 && mx < 68)       wm_focus(0);
                else if (mx >= 72 && mx < 110) wm_focus(1);
                else if (mx >= 114 && mx < 152) wm_focus(2);
                else if (mx >= 220) break; /* [END] quit WM */
                wm_render();
                continue;
            }

            /* Hit-test visible windows top-to-bottom */
            int i, hit = -1;
            for (i = WM_MAX_WINS - 1; i >= 0; i--) {
                int id = g_wm_z[i];
                if (!g_wm_vis[id]) continue;
                if (mx >= g_wm_x[id] && mx < g_wm_x[id] + g_wm_w[id] &&
                    my >= g_wm_y[id] && my < g_wm_y[id] + g_wm_h[id]) {
                    hit = id;
                    break;
                }
            }
            if (hit >= 0) {
                wm_focus(hit);
                int wx = g_wm_x[hit];
                int wy = g_wm_y[hit];
                int ww = g_wm_w[hit];
                /* Close button [x] */
                if (my < wy + 12 && mx >= wx + ww - 13) {
                    g_wm_vis[hit] = 0;
                } else if (my < wy + 12) {
                    /* Start titlebar drag */
                    g_wm_drag_id = hit;
                    g_wm_drag_ox = mx - wx;
                    g_wm_drag_oy = my - wy;
                } else if (hit == 1 && my >= wy + 42 && my <= wy + 58) {
                    /* SysMon buttons */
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
                    /* MemMap +BANK / -BANK buttons */
                    if (mx >= wx + 6 && mx < wx + 70) {
                        int nb = vmm_bank_alloc(2);
                        if (nb >= 0) g_wm_last_bank = nb;
                    } else if (mx >= wx + 76 && mx < wx + 140) {
                        int b;
                        for (b = VMM_NUM_BANKS - 1; b >= VMM_USER_FIRST; b--) {
                            if (g_bank_owner[b] > 0) { vmm_bank_free(b); break; }
                        }
                    }
                }
            }
            wm_render();
            continue;
        }

        if (etype == 1) { /* EV_KEY_DOWN */
            int key = ev & 255;
            if (key == 27) break; /* Esc exits WM */
            if (wm_top_win() == 0 && g_wm_vis[0]) {
                if (key == '\r' || key == '\n') {
                    g_term_in[g_term_in_len] = 0;
                    int saved_out = g_out_mode;
                    g_out_mode = IO_TERM;
                    k_puts("# "); k_puts(g_term_in); k_putc('\n');
                    g_out_mode = saved_out;
                    if (k_strcmp(g_term_in, "clear") == 0) {
                        term_clear();
                    } else if (k_strcmp(g_term_in, "exit") == 0) {
                        g_wm_vis[0] = 0;
                    } else if (g_term_in_len > 0) {
                        sh_exec_line_in_term(g_term_in);
                    }
                    g_term_in_len = 0;
                    g_term_in[0] = 0;
                } else if (key == 8 || key == 127) {
                    if (g_term_in_len > 0) {
                        g_term_in_len--;
                        g_term_in[g_term_in_len] = 0;
                    }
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
