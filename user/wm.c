/* ============================================================================
 * MAYNIX Pure Preemptive Multi-Window Manager Server (`user/wm.c`)
 *
 *   Zero hardcoded apps, zero hardcoded taskbar launchers!
 *   - Configured solely by `/etc/wm.conf` (resolution + visual theme)
 *   - Desktop panels & launchers are registered dynamically by `/bin/mde`
 *   - Spawns standalone `<libc/wm.h>` MEX2 apps as real preemptive processes
 *     under `kernel/proc.c` hardware timer-IRQ scheduling, each in its own
 *     isolated SHRAM bank (`USER_WIN_A` swapped automatically in `sched_tick`)
 *   - Supports Z-order stacking, cascaded placement, multi-window top-bar
 *     tabs, and click-to-focus switching on background windows or tabs!
 * ============================================================================ */

#ifdef __MAYN32__
#include "wm.h"
#include "../kernel/io.h"
/* Compact stub on MAYN32 to keep kernel well below the 64Kw LRAM ceiling */
int  cmd_wm(int interactive)            { (void)interactive; k_puts("wm: MAYN64 only\n"); return 1; }
int  wm_start_bg(void)                  { return -1; }
void wm_poll(void)                      {}
int  wm_is_running(void)                { return 0; }
int  wm_server_call(int op, int a1, int a2) { (void)op; (void)a1; (void)a2; return -1; }
void wm_on_pid_exit(int pid)            { (void)pid; }
void wm_term_putc(int ch)               { (void)ch; }
#else
#include "wm.h"
#include "coreutils.h"
#include "../include/maynix/hw.h"
#include "../include/libc/stdio.h"
#include "../include/libc/unistd.h"
#include "../include/libc/stdlib.h"
#include "../include/libc/string.h"
#include "../kernel/fs.h"
#include "../kernel/proc.h"
#include "../kernel/syscall.h"
#include "../kernel/vmm.h"
#include "../drivers/fb.h"

#ifdef __MAYN64__
#define WM_MAX_WINS   64
#else
#define WM_MAX_WINS   4
#endif
#define WM_MAX_PANEL  8
#define TITLE_H       18

static int  g_wm_inited;
static int  g_wm_bg_running;
static int  g_wm_w;
static int  g_wm_h;
static int  g_wm_bar_h;
static int  g_wm_col_bg;
static int  g_wm_col_bar;
static int  g_wm_col_acc;

/* Dynamic desktop panel registered by /bin/mde (zero hardcoded apps!) */
static int  g_panel_count;
static char g_panel_title[16];
static char g_panel_lbl[WM_MAX_PANEL * 12];
static char g_panel_cmd[WM_MAX_PANEL * 32];

/* Window Table & Z-Order Stack */
static int  g_win_used[WM_MAX_WINS];
static int  g_win_x[WM_MAX_WINS];
static int  g_win_y[WM_MAX_WINS];
static int  g_win_w[WM_MAX_WINS];
static int  g_win_h[WM_MAX_WINS];
static int  g_win_pid[WM_MAX_WINS];
static int  g_win_pending_ev[WM_MAX_WINS];
static char g_win_title[WM_MAX_WINS * 20];
static int  g_zorder[WM_MAX_WINS];
static int  g_zcount;
static int  g_wm_focus_wid;
static int  g_wm_cascade;
static int  g_wm_dirty_bg;
static int  g_repaint_idx;
static int  g_drag_win;
static int  g_drag_ox;
static int  g_drag_oy;
static int  g_resize_win;
static int  g_resize_mx;
static int  g_resize_my;
static int  g_resize_ow;
static int  g_resize_oh;

/* Per-slot launch metadata for preemptive MEX2 GUI processes (up to WM_MAX_WINS) */
static int   g_task_pid[WM_MAX_WINS];
static int   g_task_slot[WM_MAX_WINS];
static int   g_task_entry[WM_MAX_WINS];
static int   g_task_argc[WM_MAX_WINS];
static char *g_task_argv[WM_MAX_WINS * 4];
static char  g_task_argbuf[WM_MAX_WINS * 32];
#define g_wm_cfg_tmp ((char *)(SHRAM_BASE + 0x0400))
static char  g_wm_cfg_ln[48];
static char  g_wm_binp[48];
static char  g_wm_pname[16];

void wm_term_putc(int ch) {
    putc(ch);
}

static void wm_load_config(void) {
    g_wm_w       = 640;
    g_wm_h       = 480;
    g_wm_bar_h   = 22;
    g_wm_col_bg  = drv_rgb(16, 24, 40);
    g_wm_col_bar = drv_rgb(27, 42, 68);
    g_wm_col_acc = drv_rgb(56, 116, 203);

    int n = u_read_file("/etc/wm.conf", g_wm_cfg_tmp, 256);
    if (n <= 0) return;
    int i = 0;
    while (i < n) {
        int k = 0;
        while (i < n && g_wm_cfg_tmp[i] != '\n' && k < 47) g_wm_cfg_ln[k++] = g_wm_cfg_tmp[i++];
        if (i < n && g_wm_cfg_tmp[i] == '\n') i++;
        g_wm_cfg_ln[k] = 0;
        if (strncmp(g_wm_cfg_ln, "width=", 6) == 0)        g_wm_w = strtol(&g_wm_cfg_ln[6], 0);
        else if (strncmp(g_wm_cfg_ln, "height=", 7) == 0)  g_wm_h = strtol(&g_wm_cfg_ln[7], 0);
        else if (strncmp(g_wm_cfg_ln, "taskbar=", 8) == 0) g_wm_bar_h = strtol(&g_wm_cfg_ln[8], 0);
        else if (strncmp(g_wm_cfg_ln, "bg=", 3) == 0)      g_wm_col_bg = strtol(&g_wm_cfg_ln[3], 0);
        else if (strncmp(g_wm_cfg_ln, "bar=", 4) == 0)     g_wm_col_bar = strtol(&g_wm_cfg_ln[4], 0);
        else if (strncmp(g_wm_cfg_ln, "accent=", 7) == 0)  g_wm_col_acc = strtol(&g_wm_cfg_ln[7], 0);
    }
    if (g_wm_w < 256) g_wm_w = 256;
    if (g_wm_h < 192) g_wm_h = 192;
    if (g_wm_bar_h < 16 || g_wm_bar_h > 32) g_wm_bar_h = 22;
}

static void wm_ensure_init(void) {
    if (g_wm_inited) return;
    wm_load_config();
    drv_fb_set_mode(g_wm_w, g_wm_h);
    g_wm_w = drv_fb_width();
    g_wm_h = drv_fb_height();
    int i;
    for (i = 0; i < WM_MAX_WINS; i++) { g_win_used[i] = 0; g_win_pending_ev[i] = 0; g_task_pid[i] = 0; }
    g_zcount = 0;
    g_wm_focus_wid = -1;
    g_wm_cascade = 0;
    g_wm_dirty_bg = 1;
    g_repaint_idx = -1;
    g_drag_win = -1;
    g_resize_win = -1;
    g_wm_inited = 1;
}

static void wm_z_remove(int wid) {
    int i, j = 0;
    for (i = 0; i < g_zcount; i++) {
        if (g_zorder[i] != wid) g_zorder[j++] = g_zorder[i];
    }
    g_zcount = j;
}

static void wm_z_push(int wid) {
    wm_z_remove(wid);
    if (g_zcount < WM_MAX_WINS) g_zorder[g_zcount++] = wid;
}

static int wm_panel_start_x(void) {
    int n = strlen(g_panel_title[0] ? g_panel_title : "MAYNIX WM");
    int tx = 12 + n * 8 + 8;
    return (tx < 56) ? 56 : tx;
}

static void wm_draw_topbar(int active_wid) {
    drv_fb_rect(0, 0, g_wm_w, g_wm_bar_h, g_wm_col_bar);
    drv_fb_rect(0, g_wm_bar_h - 1, g_wm_w, 1, drv_rgb(64, 96, 148));
    const char *hdr = g_panel_title[0] ? g_panel_title : "MAYNIX WM";
    drv_fb_text(8, 7, hdr, drv_rgb(110, 210, 255), g_wm_col_bar);

    int bx = wm_panel_start_x();
    int i;
    for (i = 0; i < g_panel_count; i++) {
        int col = drv_rgb(44, 72, 114);
        drv_fb_rect(bx, 3, 44, 16, col);
        drv_fb_text(bx + 4, 7, &g_panel_lbl[i * 12], drv_rgb(245, 250, 255), col);
        bx += 48;
    }

    int tx = bx + 6;
    for (i = 0; i < g_zcount; i++) {
        int w = g_zorder[i];
        if (!g_win_used[w]) continue;
        if (tx + 68 >= g_wm_w - 68) break;
        int tcol = (w == active_wid) ? g_wm_col_acc : drv_rgb(38, 56, 86);
        drv_fb_rect(tx, 3, 64, 16, tcol);
        char short_t[8];
        strncpy(short_t, &g_win_title[w * 20], 8);
        drv_fb_text(tx + 4, 7, short_t, drv_rgb(245, 250, 255), tcol);
        tx += 68;
    }

    gui_draw_num(g_wm_w - 60, 7, g_wm_w, drv_rgb(160, 190, 225), g_wm_col_bar);
    drv_fb_char(g_wm_w - 36, 7, 'x', drv_rgb(130, 160, 195), g_wm_col_bar);
    gui_draw_num(g_wm_w - 28, 7, g_wm_h, drv_rgb(160, 190, 225), g_wm_col_bar);
}

static void wm_draw_titlebar(int wid, int active) {
    int x = g_win_x[wid], y = g_win_y[wid], w = g_win_w[wid], h = g_win_h[wid];
    int tcol = active ? g_wm_col_acc : drv_rgb(42, 62, 92);
    int bcol = active ? drv_rgb(100, 165, 250) : drv_rgb(64, 88, 124);
    drv_fb_rect(x + 1, y + 1, w - 2, TITLE_H - 1, tcol);
    drv_fb_text(x + 6, y + 5, &g_win_title[wid * 20], drv_rgb(250, 252, 255), tcol);
    drv_fb_rect(x + w - 16, y + 3, 13, 13, drv_rgb(172, 52, 62));
    drv_fb_char(x + w - 13, y + 6, 'X', drv_rgb(255, 255, 255), drv_rgb(172, 52, 62));
    drv_fb_box(x, y, w, h, bcol);
}

static void wm_draw_chrome(int wid, int active) {
    int x = g_win_x[wid], y = g_win_y[wid], w = g_win_w[wid], h = g_win_h[wid];
    drv_fb_rect(x + 3, y + 3, w, h, drv_rgb(8, 12, 20));
    drv_fb_rect(x, y, w, h, drv_rgb(20, 28, 44));
    wm_draw_titlebar(wid, active);
}

static void wm_draw_desktop_bg(int active_wid) {
    drv_fb_clear(g_wm_col_bg);
    int i;
    for (i = 0; i < g_zcount; i++) {
        int w = g_zorder[i];
        if (w != active_wid && g_win_used[w]) {
            wm_draw_chrome(w, 0);
        }
    }
    wm_draw_topbar(active_wid);
}

static void wm_draw_grip(int wid) {
    int x = g_win_x[wid], y = g_win_y[wid], w = g_win_w[wid], h = g_win_h[wid];
    int gx = x + w - 10, gy = y + h - 10;
    int gc = drv_rgb(125, 185, 255);
    drv_fb_rect(gx + 6, gy + 2, 2, 6, gc);
    drv_fb_rect(gx + 2, gy + 6, 6, 2, gc);
    drv_fb_rect(gx + 3, gy + 3, 2, 2, gc);
}

static int wm_any_gui_proc(void) {
    return proc_count_active() > 0;
}

static void wm_trigger_full_repaint(void) {
    drv_fb_clear(g_wm_col_bg);
    wm_draw_topbar(g_wm_focus_wid);
    g_wm_dirty_bg = 0;
    if (g_zcount > 0) {
        g_repaint_idx = 0;
        g_win_pending_ev[g_zorder[0]] = (8 << 24); /* WM_EV_REDRAW */
    } else {
        g_repaint_idx = -1;
        drv_fb_present();
    }
}

void wm_on_pid_exit(int pid) {
    int i;
    int slot = pid;
    for (i = 0; i < WM_MAX_WINS; i++) {
        if (g_win_used[i] && g_win_pid[i] == pid) {
            g_win_used[i] = 0;
            g_win_pending_ev[i] = 0;
            wm_z_remove(i);
        }
        if (g_task_pid[i] == pid) {
            slot = g_task_slot[i];
            g_task_pid[i] = 0;
            g_task_slot[i] = 0;
        }
    }
    proc_set_sh_off(pid, 0);
    mexe_free_slot(slot);
    if (g_zcount > 0) {
        g_wm_focus_wid = g_zorder[g_zcount - 1];
    } else {
        g_wm_focus_wid = -1;
    }
    wm_trigger_full_repaint();
}

static void wm_proc_trampoline(void) {
    int pid = g_cur_pid;
    int ts = -1, i;
    for (i = 0; i < WM_MAX_WINS; i++) if (g_task_pid[i] == pid) { ts = i; break; }
    if (ts >= 0) {
        ksys_set_argv(g_task_argc[ts], &g_task_argv[ts * 4]);
        call_addr(g_task_entry[ts]);
    }

    proc_irq_mask();
    wm_on_pid_exit(pid);
    proc_irq_unmask();
}

static void wm_focus_window(int target_wid) {
    if (target_wid < 0 || target_wid >= WM_MAX_WINS || !g_win_used[target_wid]) return;
    wm_z_push(target_wid);
    g_wm_focus_wid = target_wid;
    wm_trigger_full_repaint();
}

static int wm_spawn_cmd(const char *cmd) {
    if (!cmd || !cmd[0]) return -1;
    proc_irq_mask();

    int ts = -1, i;
    for (i = 0; i < WM_MAX_WINS; i++) {
        if (g_task_pid[i] == 0) { ts = i; break; }
    }
    if (ts < 0) { proc_irq_unmask(); return -1; }

    char *abuf = &g_task_argbuf[ts * 32];
    int argc = 0, pi = 0, ap = 0;
    while (cmd[pi] && argc < 4 && ap < 30) {
        while (cmd[pi] == ' ' || cmd[pi] == '\t') pi++;
        if (!cmd[pi]) break;
        g_task_argv[ts * 4 + argc] = &abuf[ap];
        while (cmd[pi] && cmd[pi] != ' ' && cmd[pi] != '\t' && ap < 30) abuf[ap++] = cmd[pi++];
        abuf[ap++] = 0;
        argc++;
    }
    if (argc == 0) { proc_irq_unmask(); return -1; }

    const char *prog = g_task_argv[ts * 4 + 0];
    int ino = mfs_resolve(g_cwd, prog);
    if (ino < 0 || g_inodes[ino].type != FT_BIN) {
        strcpy(g_wm_binp, "/bin/");
        strncat(g_wm_binp, prog, 47);
        ino = mfs_resolve(0, g_wm_binp);
    }

    /* Spawn preemptive PID; pick a MEX2 slot clear of /bin/sh & /bin/mde */
    mfs_ino_get_name(ino, g_wm_pname);
    int pid = proc_spawn_ex(g_wm_pname, fn_addr(wm_proc_trampoline), PRIO_NORMAL, 0);
    if (pid <= 0) { proc_irq_unmask(); return -1; }

    int slot = (g_hw.shram_words >= 0x1000000) ? (4 + pid) : (g_mex2_depth + pid);
    int entry = 0;
    if (ino <= 0 || mexe_load_slot(ino, slot, &entry) < 0) {
        proc_set_state(pid, 0);
        proc_irq_unmask();
        ksys_sh_exec(cmd);
        return 0;
    }

    int caller_sh_off = g_win_off[USER_WIN_A];
    int sh_off = mexe_slot_sh_off(slot);
    proc_set_sh_off(0, caller_sh_off);
    proc_set_sh_off(pid, sh_off);
    g_task_pid[ts] = pid;
    g_task_slot[ts] = slot;
    g_task_entry[ts] = entry;
    g_task_argc[ts] = argc;

    int caller_is_mde = (g_cur_pid == 0 && !g_preempt_active);
    if (!g_preempt_active) {
        proc_preempt_start(4000);
    } else {
        proc_irq_unmask();
    }

    /* When launched from MDE (PID 0), let preemptive timer-IRQ scheduler run all GUI apps! */
    if (caller_is_mde) {
        while (wm_any_gui_proc()) {}
        proc_preempt_stop();
        proc_set_sh_off(0, 0);
        vmm_map_win(USER_WIN_A, TILE_SHRAM, caller_sh_off);
    }
    return 0;
}

/* Filter raw PS/2 event for the focused window (called with timer IRQ masked) */
static int wm_filter_client_event(int wid, int ev) {
    int et = (ev >> 24) & 255;
    if (et == 6) return (6 << 24); /* WM_EV_CLOSE */
    if (et == 1) return ev;        /* WM_EV_KEY */

    int x = g_win_x[wid], y = g_win_y[wid], w = g_win_w[wid], h = g_win_h[wid];
    int cx = x + 2, cy = y + TITLE_H, cw = w - 4, ch = h - TITLE_H - 2;

    if (et == 3 || et == 7) { /* MOUSE_DOWN / RCLICK */
        int mx = ev & 4095, my = (ev >> 12) & 4095;
        if (et == 3 && my < g_wm_bar_h) {
            int pstart = wm_panel_start_x();
            int pend = pstart + g_panel_count * 48;
            if (g_panel_count > 0 && mx >= pstart && mx < pend) {
                int bi = (mx - pstart) / 48;
                if (bi >= 0 && bi < g_panel_count) {
                    proc_irq_unmask();
                    wm_spawn_cmd(&g_panel_cmd[bi * 32]);
                    proc_irq_mask();
                    return 0;
                }
            }
            /* Click on any window tab in the top bar -> switch focus! */
            int tx = pend + 6;
            int ti;
            for (ti = 0; ti < g_zcount; ti++) {
                int tw = g_zorder[ti];
                if (!g_win_used[tw]) continue;
                if (tx + 68 >= g_wm_w - 68) break;
                if (mx >= tx && mx < tx + 64) {
                    if (tw != wid) wm_focus_window(tw);
                    return 0;
                }
                tx += 68;
            }
            return 0;
        }
        if (et == 3 && mx >= x && mx < x + w && my >= y && my < y + TITLE_H) {
            if (mx >= x + w - 18) return (6 << 24); /* [X] close clicked */
            g_drag_win = wid; g_drag_ox = mx - x; g_drag_oy = my - y;
            return 0;
        }
        if (et == 3 && mx >= x + w - 14 && mx < x + w && my >= y + h - 14 && my < y + h) {
            g_resize_win = wid; g_resize_mx = mx; g_resize_my = my;
            g_resize_ow = w; g_resize_oh = h;
            return 0;
        }
        if (mx >= cx && mx < cx + cw && my >= cy && my < cy + ch) {
            int rmx = mx - cx, rmy = my - cy;
            return (et << 24) | ((rmy & 4095) << 12) | (rmx & 4095);
        }
        /* Click on any background window -> switch focus! */
        if (et == 3) {
            int zi;
            for (zi = g_zcount - 1; zi >= 0; zi--) {
                int bw = g_zorder[zi];
                if (bw == wid || !g_win_used[bw]) continue;
                if (mx >= g_win_x[bw] && mx < g_win_x[bw] + g_win_w[bw] &&
                    my >= g_win_y[bw] && my < g_win_y[bw] + g_win_h[bw]) {
                    wm_focus_window(bw);
                    return 0;
                }
            }
        }
        return 0;
    }
    if (et == 4) {
        int was_moving = (g_drag_win >= 0 || g_resize_win >= 0);
        g_drag_win = -1; g_resize_win = -1;
        if (was_moving && g_zcount > 1) wm_trigger_full_repaint();
        return 0;
    }
    if (et == 5) {
        int mx = ev & 4095, my = (ev >> 12) & 4095;
        if (g_drag_win == wid) {
            int nx = mx - g_drag_ox, ny = my - g_drag_oy;
            if (ny < g_wm_bar_h) ny = g_wm_bar_h;
            if (nx < 0) nx = 0;
            if (nx + w > g_wm_w) nx = g_wm_w - w;
            if (ny + h > g_wm_h) ny = g_wm_h - h;
            g_win_x[wid] = nx; g_win_y[wid] = ny;
            g_wm_dirty_bg = 1;
            return (8 << 24); /* WM_EV_REDRAW */
        }
        if (g_resize_win == wid) {
            int nw = g_resize_ow + (mx - g_resize_mx);
            int nh = g_resize_oh + (my - g_resize_my);
            if (nw < 180) nw = 180;
            if (nh < 120) nh = 120;
            if (x + nw > g_wm_w) nw = g_wm_w - x;
            if (y + nh > g_wm_h) nh = g_wm_h - y;
            g_win_w[wid] = nw; g_win_h[wid] = nh;
            g_wm_dirty_bg = 1;
            return (8 << 24); /* WM_EV_REDRAW */
        }
        if (mx >= cx && mx < cx + cw && my >= cy && my < cy + ch) {
            int rmx = mx - cx, rmy = my - cy;
            return (5 << 24) | ((rmy & 4095) << 12) | (rmx & 4095);
        }
        return 0;
    }
    return 0;
}

#ifdef __MAYN64__
static int wm_is_occluded(int wid) {
    int i, above = 0;
    int x1 = g_win_x[wid], y1 = g_win_y[wid], r1 = x1 + g_win_w[wid], b1 = y1 + g_win_h[wid];
    for (i = 0; i < g_zcount; i++) {
        int w = g_zorder[i];
        if (w == wid) { above = 1; continue; }
        if (!above || !g_win_used[w]) continue;
        int x2 = g_win_x[w], y2 = g_win_y[w], r2 = x2 + g_win_w[w], b2 = y2 + g_win_h[w];
        if (x1 < r2 && r1 > x2 && y1 < b2 && b1 > y2) return 1;
    }
    return 0;
}
#else
static int wm_is_occluded(int wid) { (void)wid; return 1; }
#endif

/* Kernel SYS_WM (39) server dispatcher for standalone <libc/wm.h> apps */
int wm_server_call(int op, int a1, int a2) {
    wm_ensure_init();
    if (op == 10) { /* WM_OP_SPAWN */
        return wm_spawn_cmd((const char *)a1);
    }
    if (op == 0) { /* WM_OP_CREATE */
        proc_irq_mask();
        int wid = -1, i;
        for (i = 0; i < WM_MAX_WINS; i++) if (!g_win_used[i]) { wid = i; break; }
        if (wid < 0) { proc_irq_unmask(); return -1; }
        int req_w = (a2 >> 16) & 0xFFFF;
        int req_h = a2 & 0xFFFF;
        if (req_w < 180) req_w = 180;
        if (req_h < 120) req_h = 120;
        if (req_w > g_wm_w - 16) req_w = g_wm_w - 16;
        if (req_h > g_wm_h - g_wm_bar_h - 24) req_h = g_wm_h - g_wm_bar_h - 24;

        if (g_zcount > 0) {
            int prev = g_zorder[g_zcount - 1];
            if (g_win_used[prev]) wm_draw_titlebar(prev, 0);
        }

        int cx = 24 + (g_wm_cascade & 3) * 38;
        int cy = g_wm_bar_h + 14 + (g_wm_cascade & 3) * 26;
        g_wm_cascade++;
        if (cx + req_w > g_wm_w - 8) cx = g_wm_w - req_w - 8;
        if (cy + req_h > g_wm_h - 8) cy = g_wm_h - req_h - 8;
        if (cx < 4) cx = 4;
        if (cy < g_wm_bar_h + 2) cy = g_wm_bar_h + 2;

        g_win_used[wid] = 1;
        g_win_pid[wid] = g_cur_pid;
        g_win_pending_ev[wid] = 0;
        g_win_w[wid] = req_w;
        g_win_h[wid] = req_h;
        g_win_x[wid] = cx;
        g_win_y[wid] = cy;
        strncpy(&g_win_title[wid * 20], a1 ? (const char *)a1 : "App", 20);
        wm_z_push(wid);
        g_wm_focus_wid = wid;
        if (g_zcount == 1) g_wm_dirty_bg = 1;
        else g_wm_dirty_bg = 0;
        g_drag_win = -1; g_resize_win = -1;
        proc_irq_unmask();
        return wid;
    }
    if (op == 1) { /* WM_OP_DESTROY */
        proc_irq_mask();
        if (a1 >= 0 && a1 < WM_MAX_WINS) { g_win_used[a1] = 0; g_win_pending_ev[a1] = 0; }
        wm_z_remove(a1);
        g_drag_win = -1; g_resize_win = -1;
        int top = (g_zcount > 0) ? g_zorder[g_zcount - 1] : -1;
        g_wm_focus_wid = top;
        wm_trigger_full_repaint();
        proc_irq_unmask();
        return 0;
    }
    if (op == 8) { /* WM_OP_PANEL_RESET */
        proc_irq_mask();
        g_panel_count = 0;
        if (a1) strncpy(g_panel_title, (const char *)a1, 16);
        else g_panel_title[0] = 0;
        proc_irq_unmask();
        return 0;
    }
    if (op == 9) { /* WM_OP_PANEL_ADD */
        proc_irq_mask();
        if (g_panel_count >= WM_MAX_PANEL || !a1 || !a2) { proc_irq_unmask(); return -1; }
        strncpy(&g_panel_lbl[g_panel_count * 12], (const char *)a1, 12);
        strncpy(&g_panel_cmd[g_panel_count * 32], (const char *)a2, 32);
        g_panel_count++;
        int r = g_panel_count;
        proc_irq_unmask();
        return r;
    }
    if (a1 < 0 || a1 >= WM_MAX_WINS || !g_win_used[a1]) return -1;
    if (op == 2) { /* WM_OP_GET_POS */
        int cx = g_win_x[a1] + 2, cy = g_win_y[a1] + TITLE_H;
        return ((cx & 0xFFFF) << 16) | (cy & 0xFFFF);
    }
    if (op == 3) { /* WM_OP_GET_SIZE */
        int cw = g_win_w[a1] - 4, ch = g_win_h[a1] - TITLE_H - 2;
        return ((cw & 0xFFFF) << 16) | (ch & 0xFFFF);
    }
    if (op == 4) { /* WM_OP_BEGIN_DRAW */
        proc_irq_mask();
        if (g_repaint_idx >= 0) {
            if (g_repaint_idx < g_zcount && a1 == g_zorder[g_repaint_idx]) {
                wm_draw_chrome(a1, (a1 == g_wm_focus_wid) ? 1 : 0);
            }
            return 0;
        }
        if (g_preempt_active && a1 != g_wm_focus_wid) {
            if (wm_is_occluded(a1)) return 0;
            wm_draw_chrome(a1, 0);
            return 0;
        }
        if (g_wm_dirty_bg) {
            wm_draw_desktop_bg(a1);
            g_wm_dirty_bg = 0;
        } else {
            wm_draw_topbar(a1);
        }
        wm_draw_chrome(a1, 1);
        return 0;
    }
    if (op == 5) { /* WM_OP_END_DRAW */
        if (g_repaint_idx >= 0 && g_repaint_idx < g_zcount && a1 == g_zorder[g_repaint_idx]) {
            if (a1 == g_wm_focus_wid) wm_draw_grip(a1);
            g_repaint_idx++;
            if (g_repaint_idx < g_zcount) {
                g_win_pending_ev[g_zorder[g_repaint_idx]] = (8 << 24); /* WM_EV_REDRAW */
            } else {
                g_repaint_idx = -1;
                drv_fb_present();
            }
        } else if (!g_preempt_active || a1 == g_wm_focus_wid) {
            wm_draw_grip(a1);
            drv_fb_present();
        } else if (!wm_is_occluded(a1)) {
            drv_fb_present();
        }
        proc_irq_unmask();
        return 0;
    }
    if (op == 6) { /* WM_OP_WAIT_EV */
        while (1) {
            proc_irq_mask();
            if (g_win_pending_ev[a1] != 0) {
                int pev = g_win_pending_ev[a1];
                g_win_pending_ev[a1] = 0;
                proc_irq_unmask();
                return pev;
            }
            if (!g_preempt_active) {
                int out = wm_filter_client_event(a1, drv_ps2_wait());
                proc_irq_unmask();
                if (out != 0) return out;
            } else if (a1 == g_wm_focus_wid) {
                if (drv_ps2_count() > 0) {
                    int out = wm_filter_client_event(a1, drv_ps2_pop());
                    proc_irq_unmask();
                    if (out != 0) return out;
                } else {
                    proc_irq_unmask();
                }
            } else {
                proc_irq_unmask();
            }
        }
    }
    if (op == 7) { /* WM_OP_POLL_EV */
        proc_irq_mask();
        if (g_win_pending_ev[a1] != 0) {
            int pev = g_win_pending_ev[a1];
            g_win_pending_ev[a1] = 0;
            proc_irq_unmask();
            return pev;
        }
        if (!g_preempt_active || a1 == g_wm_focus_wid) {
            while (drv_ps2_count() > 0) {
                int out = wm_filter_client_event(a1, drv_ps2_pop());
                if (out != 0) { proc_irq_unmask(); return out; }
            }
        }
        proc_irq_unmask();
        return 0;
    }
    return -1;
}

int wm_is_running(void) { return g_wm_bg_running; }

int wm_start_bg(void) {
    wm_ensure_init();
    wm_draw_desktop_bg(-1);
    drv_fb_present();
    g_wm_bg_running = 1;
    puts("[wm server running on core 0 alongside UART console]\n");
    return 0;
}

void wm_poll(void) {
    if (!g_wm_bg_running) return;
    while (drv_ps2_count() > 0) {
        int ev = drv_ps2_pop();
        int et = (ev >> 24) & 255;
        if (et == 6 || (et == 1 && (ev & 0xFFFF) == 27)) {
            g_wm_bg_running = 0;
            return;
        }
    }
}

int cmd_wm(int interactive) {
    wm_ensure_init();
    wm_draw_desktop_bg(-1);
    drv_fb_present();
    if (!interactive) {
        printf("wm: %dx%d pure WM server (run 'mde' for desktop environment)\n", g_wm_w, g_wm_h);
        return 0;
    }
    int mde_ino = mfs_resolve(0, "/bin/mde");
    if (mde_ino > 0 && g_inodes[mde_ino].type == FT_BIN) {
        char *av[2];
        av[0] = "/bin/mde";
        av[1] = (char *)0;
        int rc = 0;
        mexe_exec_argv(mde_ino, 1, av, &rc);
        return rc;
    }
    return 1;
}
#endif
