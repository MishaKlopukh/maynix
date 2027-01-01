#ifndef MAYNIX_LIBC_WM_H
#define MAYNIX_LIBC_WM_H

/* ============================================================================
 * MAYNIX Pure Userspace Preemptive Multi-Window Manager (`include/libc/wm.h`)
 *
 *   Header-only & self-contained (zero kernel WM code, zero external libc
 *   dependencies) — works identically on BOTH MAYN64 and MAYN32!
 *   - Shared WM state (`wm_state_t`, <2200 words) lives in SHRAM Bank
 *     `SHRAM_BASE + 0x1F000` (4Kw reserved, cleared by kernel ksys_init).
 *   - Configured solely by `/etc/wm.conf` (resolution + visual theme).
 *   - Desktop panels & launchers are registered dynamically by `/bin/mde`.
 *   - Spawns standalone GUI apps via `spawn(..., SPAWN_PREEMPT)`.
 *   - Uses batched `SYS_GFX` (32), `SYS_KSTAT` (53), `SYS_SPAWN` (45), `SYS_KILL` (47).
 * ============================================================================ */

#include "gfx.h"
#include "../maynix/syscall.h"
#include "../maynix/hwinfo.h"

/* Window Manager Client Events (returned by wm_wait_event / wm_poll_event) */
#define WM_EV_NONE       0
#define WM_EV_KEY        1 /* key = ev & 0xFFFF */
#define WM_EV_MOUSE_DOWN 3 /* client-rel mx = ev & 4095, my = (ev >> 12) & 4095 */
#define WM_EV_MOUSE_UP   4
#define WM_EV_MOUSE_MOVE 5
#define WM_EV_CLOSE      6 /* [X] clicked, ESC on chrome, or SDL quit */
#define WM_EV_RCLICK     7
#define WM_EV_REDRAW     8 /* window was moved or resized -> app should redraw */

#define WM_STATE_MAGIC   0x574D5354 /* "WMST" */
#define WM_MAX_WINS      64
#define WM_MAX_PANEL     8
#define WM_TITLE_H       18

#ifdef __MAYN64__
#define WM_SHRAM_STATE_ADDR 0x100000001F000
#else
#define WM_SHRAM_STATE_ADDR 0x11F000
#endif

typedef struct {
    int  magic;
    int  inited;
    int  desktop_pid; /* sole hardware-input consumer when a desktop is live */
    int  w;
    int  h;
    int  bar_h;
    int  col_bg;
    int  col_bar;
    int  col_acc;
    int  panel_count;
    char panel_title[16];
    char panel_lbl[WM_MAX_PANEL * 12];
    char panel_cmd[WM_MAX_PANEL * 32];
    int  win_used[WM_MAX_WINS];
    int  win_x[WM_MAX_WINS];
    int  win_y[WM_MAX_WINS];
    int  win_w[WM_MAX_WINS];
    int  win_h[WM_MAX_WINS];
    int  win_pid[WM_MAX_WINS];
    int  win_pending_ev[WM_MAX_WINS];
    int  win_event_head[WM_MAX_WINS];
    int  win_event_count[WM_MAX_WINS];
    int  win_events[WM_MAX_WINS * 8];
    int  win_chrome_dirty[WM_MAX_WINS]; /* 0=clean, 1=full chrome+client, 2=titlebar only */
    int  zorder[WM_MAX_WINS];
    char win_title[WM_MAX_WINS * 20];
    int  zcount;
    int  focus_wid;
    int  cascade;
    int  dirty_bg;
    int  dirty_bar;
    int  repaint_idx;
    int  last_prune_tick;
    int  peek_ev;
    int  drag_win;
    int  drag_ox;
    int  drag_oy;
    int  drag_old_x;
    int  drag_old_y;
    int  drag_old_w;
    int  drag_old_h;
    int  resize_win;
    int  resize_mx;
    int  resize_my;
    int  resize_ow;
    int  resize_oh;
} wm_state_t;

static wm_state_t *g_wm_state_ptr;
static int g_wmc_x;
static int g_wmc_y;
static int g_wmc_w;
static int g_wmc_h;
static int g_wmc_skip;
static int g_wmc_need_full;
static int g_wmc_locked;

/* Tiny self-contained string/number helpers (no external libc needed) */
static int wm_strlen(const char *s) {
    int n = 0;
    if (!s) return 0;
    while (s[n]) n++;
    return n;
}

static int wm_strncmp(const char *a, const char *b, int n) {
    int i;
    for (i = 0; i < n; i++) {
        if (a[i] != b[i] || a[i] == 0) return a[i] - b[i];
    }
    return 0;
}

static void wm_strncpy(char *dst, const char *src, int cap) {
    int i = 0;
    if (cap <= 0) return;
    if (src) {
        while (i < cap - 1 && src[i]) { dst[i] = src[i]; i++; }
    }
    dst[i] = 0;
}

static int wm_parse_int(const char *s) {
    int i = 0, sign = 1, base = 10, val = 0;
    while (s[i] == ' ' || s[i] == '\t') i++;
    if (s[i] == '-') { sign = -1; i++; }
    else if (s[i] == '+') i++;
    if (s[i] == '0' && (s[i + 1] == 'x' || s[i + 1] == 'X')) { base = 16; i += 2; }
    while (s[i]) {
        int c = s[i], d = -1;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        if (d < 0 || d >= base) break;
        val = val * base + d;
        i++;
    }
    return val * sign;
}

static void wm_draw_num_abs(int x, int y, int n, int fg, int bg) {
    char buf[26];
    int len = gfx_fmt_int(n, buf);
    gfx_text_n(x, y, buf, len, fg, bg);
}

static wm_state_t *wm_state(void) {
    if (g_wm_state_ptr) return g_wm_state_ptr;
    hwinfo_t hi;
    if (hwinfo(&hi) == 0 && hi.shram_words >= 0x140000) {
        g_wm_state_ptr = (wm_state_t *)WM_SHRAM_STATE_ADDR;
    } else {
        int *p = gfx_slot_alloc(2304);
        if (p) {
            p[0] = 0;
            p[1] = 0;
            g_wm_state_ptr = (wm_state_t *)p;
        } else {
            g_wm_state_ptr = (wm_state_t *)WM_SHRAM_STATE_ADDR;
        }
    }
    return g_wm_state_ptr;
}

static void wm_load_config(wm_state_t *wm) {
    wm->w       = 640;
    wm->h       = 480;
    wm->bar_h   = 22;
    wm->col_bg  = rgb(16, 24, 40);
    wm->col_bar = rgb(27, 42, 68);
    wm->col_acc = rgb(56, 116, 203);

    int fd = open("/etc/wm.conf", 0);
    if (fd < 0) return;
    char tmp[256];
    int n = read(fd, tmp, 255);
    close(fd);
    if (n <= 0) return;
    tmp[n] = 0;

    char ln[48];
    int i = 0;
    while (i < n) {
        int k = 0;
        while (i < n && tmp[i] != '\n' && k < 47) ln[k++] = tmp[i++];
        if (i < n && tmp[i] == '\n') i++;
        ln[k] = 0;
        if (wm_strncmp(ln, "width=", 6) == 0)        wm->w = wm_parse_int(&ln[6]);
        else if (wm_strncmp(ln, "height=", 7) == 0)  wm->h = wm_parse_int(&ln[7]);
        else if (wm_strncmp(ln, "taskbar=", 8) == 0) wm->bar_h = wm_parse_int(&ln[8]);
        else if (wm_strncmp(ln, "bg=", 3) == 0)      wm->col_bg = wm_parse_int(&ln[3]);
        else if (wm_strncmp(ln, "bar=", 4) == 0)     wm->col_bar = wm_parse_int(&ln[4]);
        else if (wm_strncmp(ln, "accent=", 7) == 0)  wm->col_acc = wm_parse_int(&ln[7]);
    }
    if (wm->w < 256) wm->w = 256;
    if (wm->h < 192) wm->h = 192;
    if (wm->bar_h < 16 || wm->bar_h > 32) wm->bar_h = 22;
}

static wm_state_t *wm_ensure_init(void) {
    wm_state_t *wm = wm_state();
    if (wm->magic == WM_STATE_MAGIC && wm->inited) return wm;
    kstat(KSTAT_IRQ_MASK, 0, 0);
    if (wm->magic == WM_STATE_MAGIC && wm->inited) {
        kstat(KSTAT_IRQ_UNMASK, 0, 0);
        return wm;
    }
    wm->magic = WM_STATE_MAGIC;
    wm->desktop_pid = 0;
    wm->panel_count = 0;
    wm->panel_title[0] = 0;
    wm_load_config(wm);
    gfx_set_mode(wm->w, wm->h);
    wm->w = gfx_width();
    wm->h = gfx_height();
    int i;
    for (i = 0; i < WM_MAX_WINS; i++) {
        wm->win_used[i] = 0;
        wm->win_pid[i] = 0;
        wm->win_pending_ev[i] = 0;
        wm->win_event_head[i] = 0;
        wm->win_event_count[i] = 0;
        wm->win_chrome_dirty[i] = 0;
    }
    wm->zcount = 0;
    wm->focus_wid = -1;
    wm->cascade = 0;
    wm->dirty_bg = 1;
    wm->dirty_bar = 1;
    wm->repaint_idx = -1;
    wm->last_prune_tick = 0;
    wm->peek_ev = 0;
    wm->drag_win = -1;
    wm->drag_old_w = 0;
    wm->drag_old_h = 0;
    wm->resize_win = -1;
    wm->inited = 1;
    kstat(KSTAT_IRQ_UNMASK, 0, 0);
    return wm;
}

static void wm_z_remove(wm_state_t *wm, int wid) {
    int i, j = 0;
    for (i = 0; i < wm->zcount; i++) {
        if (wm->zorder[i] != wid) wm->zorder[j++] = wm->zorder[i];
    }
    wm->zcount = j;
}

static void wm_z_push(wm_state_t *wm, int wid) {
    wm_z_remove(wm, wid);
    if (wm->zcount < WM_MAX_WINS) wm->zorder[wm->zcount++] = wid;
}

static int wm_panel_start_x(wm_state_t *wm) {
    const char *hdr = wm->panel_title[0] ? wm->panel_title : "MAYNIX WM";
    int tx = 12 + wm_strlen(hdr) * 8 + 8;
    return (tx < 56) ? 56 : tx;
}

static void wm_draw_topbar(wm_state_t *wm, int active_wid) {
    gfx_rect(0, 0, wm->w, wm->bar_h, wm->col_bar);
    gfx_rect(0, wm->bar_h - 1, wm->w, 1, rgb(64, 96, 148));
    const char *hdr = wm->panel_title[0] ? wm->panel_title : "MAYNIX WM";
    gfx_text(8, 7, hdr, rgb(110, 210, 255), wm->col_bar);

    int bx = wm_panel_start_x(wm);
    int i;
    for (i = 0; i < wm->panel_count; i++) {
        int col = rgb(44, 72, 114);
        gfx_rect(bx, 3, 44, 16, col);
        gfx_text(bx + 4, 7, &wm->panel_lbl[i * 12], rgb(245, 250, 255), col);
        bx += 48;
    }

    int tx = bx + 6;
    for (i = 0; i < wm->zcount; i++) {
        int w = wm->zorder[i];
        if (!wm->win_used[w]) continue;
        if (tx + 68 >= wm->w - 68) break;
        int tcol = (w == active_wid) ? wm->col_acc : rgb(38, 56, 86);
        gfx_rect(tx, 3, 64, 16, tcol);
        char short_t[8];
        wm_strncpy(short_t, &wm->win_title[w * 20], 8);
        gfx_text(tx + 4, 7, short_t, rgb(245, 250, 255), tcol);
        tx += 68;
    }

    wm_draw_num_abs(wm->w - 60, 7, wm->w, rgb(160, 190, 225), wm->col_bar);
    gfx_char(wm->w - 36, 7, 'x', rgb(130, 160, 195), wm->col_bar);
    wm_draw_num_abs(wm->w - 28, 7, wm->h, rgb(160, 190, 225), wm->col_bar);
}

static void wm_draw_titlebar(wm_state_t *wm, int wid, int active) {
    int x = wm->win_x[wid], y = wm->win_y[wid], w = wm->win_w[wid], h = wm->win_h[wid];
    int tcol = active ? wm->col_acc : rgb(42, 62, 92);
    int bcol = active ? rgb(100, 165, 250) : rgb(64, 88, 124);
    gfx_rect(x + 1, y + 1, w - 2, WM_TITLE_H - 1, tcol);
    gfx_text(x + 6, y + 5, &wm->win_title[wid * 20], rgb(250, 252, 255), tcol);
    gfx_rect(x + w - 16, y + 3, 13, 13, rgb(172, 52, 62));
    gfx_char(x + w - 13, y + 6, 'X', rgb(255, 255, 255), rgb(172, 52, 62));
    gfx_box(x, y, w, h, bcol);
}

static void wm_draw_chrome(wm_state_t *wm, int wid, int active) {
    int x = wm->win_x[wid], y = wm->win_y[wid], w = wm->win_w[wid], h = wm->win_h[wid];
    gfx_rect(x + 3, y + 3, w, h, rgb(8, 12, 20));
    gfx_rect(x, y, w, h, rgb(20, 28, 44));
    wm_draw_titlebar(wm, wid, active);
}

static void wm_draw_desktop_bg(wm_state_t *wm, int active_wid) {
    gfx_clear(wm->col_bg);
    int i;
    for (i = 0; i < wm->zcount; i++) {
        int w = wm->zorder[i];
        if (w != active_wid && wm->win_used[w]) {
            wm_draw_chrome(wm, w, 0);
        }
    }
    wm_draw_topbar(wm, active_wid);
}

static void wm_draw_grip(wm_state_t *wm, int wid) {
    int x = wm->win_x[wid], y = wm->win_y[wid], w = wm->win_w[wid], h = wm->win_h[wid];
    int gx = x + w - 10, gy = y + h - 10;
    int gc = rgb(125, 185, 255);
    gfx_rect(gx + 6, gy + 2, 2, 6, gc);
    gfx_rect(gx + 2, gy + 6, 6, 2, gc);
    gfx_rect(gx + 3, gy + 3, 2, 2, gc);
}

static void wm_trigger_full_repaint(wm_state_t *wm) {
    gfx_clear(wm->col_bg);
    wm_draw_topbar(wm, wm->focus_wid);
    wm->dirty_bg = 0;
    wm->dirty_bar = 0;
    wm->drag_old_w = 0;
    wm->drag_old_h = 0;
    int i;
    for (i = 0; i < wm->zcount; i++) {
        int w = wm->zorder[i];
        if (wm->win_used[w]) wm->win_chrome_dirty[w] = 1;
    }
    if (wm->zcount > 0) {
        wm->repaint_idx = 0;
        wm->win_pending_ev[wm->zorder[0]] = (8 << 24); /* WM_EV_REDRAW */
        gfx_flush();
    } else {
        wm->repaint_idx = -1;
        gfx_present();
    }
}

static void wm_prune_dead(wm_state_t *wm, int force) {
    int now = ticks();
    if (!force && wm->last_prune_tick != 0 && (now - wm->last_prune_tick) < 100000) return;
    wm->last_prune_tick = now;
    int i, pruned = 0;
    for (i = wm->zcount - 1; i >= 0; i--) {
        int wid = wm->zorder[i];
        if (wid < 0 || wid >= WM_MAX_WINS) continue;
        if (!wm->win_used[wid]) {
            wm_z_remove(wm, wid);
            pruned = 1;
        } else if (wm->win_pid[wid] > 0 && kill(wm->win_pid[wid], 0) < 0) {
            wm->win_used[wid] = 0;
            wm->win_pid[wid] = 0;
            wm->win_pending_ev[wid] = 0;
            wm->win_chrome_dirty[wid] = 0;
            wm_z_remove(wm, wid);
            pruned = 1;
        }
    }
    if (pruned) {
        wm->focus_wid = (wm->zcount > 0) ? wm->zorder[wm->zcount - 1] : -1;
        wm_trigger_full_repaint(wm);
    }
}

static void wm_focus_window(wm_state_t *wm, int target_wid) {
    if (target_wid < 0 || target_wid >= WM_MAX_WINS || !wm->win_used[target_wid]) return;
    wm_z_push(wm, target_wid);
    wm->focus_wid = target_wid;
    wm_trigger_full_repaint(wm);
}

static int wm_spawn_ex(const char *cmd, int extra_flags) {
    if (!cmd || !cmd[0]) return -1;
    char buf[96];
    char *av[8];
    int argc = 0, i = 0, p = 0;
    while (cmd[i] && argc < 7 && p < 94) {
        while (cmd[i] == ' ' || cmd[i] == '\t') i++;
        if (!cmd[i]) break;
        av[argc++] = &buf[p];
        while (cmd[i] && cmd[i] != ' ' && cmd[i] != '\t' && p < 94) buf[p++] = cmd[i++];
        buf[p++] = 0;
    }
    if (argc == 0) return -1;
    av[argc] = (char *)0;
    return spawn(av[0], av, SPAWN_PREEMPT | extra_flags);
}

static int wm_spawn(const char *cmd) {
    return wm_spawn_ex(cmd, 0);
}

static int wm_is_occluded(wm_state_t *wm, int wid) {
    int i, above = 0;
    int x1 = wm->win_x[wid], y1 = wm->win_y[wid], r1 = x1 + wm->win_w[wid], b1 = y1 + wm->win_h[wid];
    for (i = 0; i < wm->zcount; i++) {
        int w = wm->zorder[i];
        if (w == wid) { above = 1; continue; }
        if (!above || !wm->win_used[w]) continue;
        int x2 = wm->win_x[w], y2 = wm->win_y[w], r2 = x2 + wm->win_w[w], b2 = y2 + wm->win_h[w];
        if (x1 < r2 && r1 > x2 && y1 < b2 && b1 > y2) return 1;
    }
    return 0;
}

static int wm_ps2_next(wm_state_t *wm, int blocking) {
    int ev;
    if (wm->peek_ev != 0) {
        ev = wm->peek_ev;
        wm->peek_ev = 0;
    } else if (blocking) {
        ev = ps2_wait();
    } else if (ps2_count() > 0) {
        ev = ps2_pop();
    } else {
        return 0;
    }
    if (((ev >> 24) & 255) == 5) {
        while (ps2_count() > 0) {
            int nxt = ps2_pop();
            if (((nxt >> 24) & 255) == 5) {
                ev = nxt;
            } else {
                wm->peek_ev = nxt;
                break;
            }
        }
    }
    return ev;
}

static int wm_filter_client_event(wm_state_t *wm, int wid, int ev) {
    int et = (ev >> 24) & 255;
    if (et == 6) return (6 << 24); /* WM_EV_CLOSE */
    if (et == 1) return ev;        /* WM_EV_KEY */

    int x = wm->win_x[wid], y = wm->win_y[wid], w = wm->win_w[wid], h = wm->win_h[wid];
    int cx = x + 2, cy = y + WM_TITLE_H, cw = w - 4, ch = h - WM_TITLE_H - 2;

    if (et == 3 || et == 7) { /* MOUSE_DOWN / RCLICK */
        int mx = ev & 4095, my = (ev >> 12) & 4095;
        if (et == 3 && my < wm->bar_h) {
            int pstart = wm_panel_start_x(wm);
            int pend = pstart + wm->panel_count * 48;
            if (wm->panel_count > 0 && mx >= pstart && mx < pend) {
                int bi = sdiv(mx - pstart, 48);
                if (bi >= 0 && bi < wm->panel_count) {
                    kstat(KSTAT_IRQ_UNMASK, 0, 0);
                    wm_spawn_ex(&wm->panel_cmd[bi * 32], SPAWN_NOWAIT);
                    kstat(KSTAT_IRQ_MASK, 0, 0);
                    return 0;
                }
            }
            /* Click on any window tab in the top bar -> switch focus! */
            int tx = pend + 6;
            int ti;
            for (ti = 0; ti < wm->zcount; ti++) {
                int tw = wm->zorder[ti];
                if (!wm->win_used[tw]) continue;
                if (tx + 68 >= wm->w - 68) break;
                if (mx >= tx && mx < tx + 64) {
                    if (tw != wid) wm_focus_window(wm, tw);
                    return 0;
                }
                tx += 68;
            }
            return 0;
        }
        if (et == 3 && mx >= x && mx < x + w && my >= y && my < y + WM_TITLE_H) {
            if (mx >= x + w - 18) return (6 << 24); /* [X] close clicked */
            wm->drag_win = wid; wm->drag_ox = mx - x; wm->drag_oy = my - y;
            return 0;
        }
        if (et == 3 && mx >= x + w - 14 && mx < x + w && my >= y + h - 14 && my < y + h) {
            wm->resize_win = wid; wm->resize_mx = mx; wm->resize_my = my;
            wm->resize_ow = w; wm->resize_oh = h;
            return 0;
        }
        if (mx >= cx && mx < cx + cw && my >= cy && my < cy + ch) {
            int rmx = mx - cx, rmy = my - cy;
            return (et << 24) | ((rmy & 4095) << 12) | (rmx & 4095);
        }
        /* Click on any background window -> switch focus! */
        if (et == 3) {
            int zi;
            for (zi = wm->zcount - 1; zi >= 0; zi--) {
                int bw = wm->zorder[zi];
                if (bw == wid || !wm->win_used[bw]) continue;
                if (mx >= wm->win_x[bw] && mx < wm->win_x[bw] + wm->win_w[bw] &&
                    my >= wm->win_y[bw] && my < wm->win_y[bw] + wm->win_h[bw]) {
                    wm_focus_window(wm, bw);
                    return 0;
                }
            }
        }
        return 0;
    }
    if (et == 4) {
        int was_moving = (wm->drag_win >= 0 || wm->resize_win >= 0);
        wm->drag_win = -1; wm->resize_win = -1;
        if (was_moving && wm->zcount > 1) wm_trigger_full_repaint(wm);
        return 0;
    }
    if (et == 5) {
        int mx = ev & 4095, my = (ev >> 12) & 4095;
        if (wm->drag_win == wid) {
            int nx = mx - wm->drag_ox, ny = my - wm->drag_oy;
            if (ny < wm->bar_h) ny = wm->bar_h;
            if (nx < 0) nx = 0;
            if (nx + w > wm->w) nx = wm->w - w;
            if (ny + h > wm->h) ny = wm->h - h;
            if (nx == x && ny == y) return 0;
            if (wm->drag_old_w == 0) {
                wm->drag_old_x = x; wm->drag_old_y = y;
                wm->drag_old_w = w; wm->drag_old_h = h;
            }
            wm->win_x[wid] = nx; wm->win_y[wid] = ny;
            wm->dirty_bg = 1;
            wm->win_chrome_dirty[wid] = 1;
            return (8 << 24); /* WM_EV_REDRAW */
        }
        if (wm->resize_win == wid) {
            int nw = wm->resize_ow + (mx - wm->resize_mx);
            int nh = wm->resize_oh + (my - wm->resize_my);
            if (nw < 180) nw = 180;
            if (nh < 120) nh = 120;
            if (x + nw > wm->w) nw = wm->w - x;
            if (y + nh > wm->h) nh = wm->h - y;
            if (nw == w && nh == h) return 0;
            if (wm->drag_old_w == 0) {
                wm->drag_old_x = x; wm->drag_old_y = y;
                wm->drag_old_w = w; wm->drag_old_h = h;
            }
            wm->win_w[wid] = nw; wm->win_h[wid] = nh;
            wm->dirty_bg = 1;
            wm->win_chrome_dirty[wid] = 1;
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

static int wm_create(const char *title, int req_w, int req_h) {
    wm_state_t *wm = wm_ensure_init();
    kstat(KSTAT_IRQ_MASK, 0, 0);
    wm_prune_dead(wm, 1);
    int wid = -1, i;
    for (i = 0; i < WM_MAX_WINS; i++) {
        if (!wm->win_used[i]) { wid = i; break; }
    }
    if (wid < 0) { kstat(KSTAT_IRQ_UNMASK, 0, 0); return -1; }
    if (req_w < 180) req_w = 180;
    if (req_h < 120) req_h = 120;
    if (req_w > wm->w - 16) req_w = wm->w - 16;
    if (req_h > wm->h - wm->bar_h - 24) req_h = wm->h - wm->bar_h - 24;

    if (wm->zcount > 0) {
        int prev = wm->zorder[wm->zcount - 1];
        if (wm->win_used[prev]) {
            wm_draw_titlebar(wm, prev, 0);
            gfx_flush();
        }
    }

    int cx = 24 + (wm->cascade & 3) * 38;
    int cy = wm->bar_h + 14 + (wm->cascade & 3) * 26;
    wm->cascade++;
    if (cx + req_w > wm->w - 8) cx = wm->w - req_w - 8;
    if (cy + req_h > wm->h - 8) cy = wm->h - req_h - 8;
    if (cx < 4) cx = 4;
    if (cy < wm->bar_h + 2) cy = wm->bar_h + 2;

    wm->win_used[wid] = 1;
    wm->win_pid[wid] = getpid();
    wm->win_pending_ev[wid] = 0;
    wm->win_event_head[wid] = 0;
    wm->win_event_count[wid] = 0;
    wm->win_chrome_dirty[wid] = 1;
    wm->win_w[wid] = req_w;
    wm->win_h[wid] = req_h;
    wm->win_x[wid] = cx;
    wm->win_y[wid] = cy;
    wm_strncpy(&wm->win_title[wid * 20], title ? title : "App", 20);
    wm_z_push(wm, wid);
    wm->focus_wid = wid;
    wm->dirty_bg = (wm->zcount == 1) ? 1 : 0;
    wm->dirty_bar = 1;
    wm->drag_win = -1;
    wm->drag_old_w = 0;
    wm->drag_old_h = 0;
    wm->resize_win = -1;
    kstat(KSTAT_IRQ_UNMASK, 0, 0);
    return wid;
}

static void wm_destroy(int wid) {
    wm_state_t *wm = wm_ensure_init();
    kstat(KSTAT_IRQ_MASK, 0, 0);
    if (wid >= 0 && wid < WM_MAX_WINS) {
        wm->win_used[wid] = 0;
        wm->win_pid[wid] = 0;
        wm->win_pending_ev[wid] = 0;
        wm->win_chrome_dirty[wid] = 0;
    }
    wm_z_remove(wm, wid);
    wm->drag_win = -1;
    wm->drag_old_w = 0;
    wm->drag_old_h = 0;
    wm->resize_win = -1;
    wm->focus_wid = (wm->zcount > 0) ? wm->zorder[wm->zcount - 1] : -1;
    wm_trigger_full_repaint(wm);
    kstat(KSTAT_IRQ_UNMASK, 0, 0);
}

static void wm_refresh_geom(int wid) {
    wm_state_t *wm = wm_ensure_init();
    if (wid < 0 || wid >= WM_MAX_WINS || !wm->win_used[wid]) return;
    g_wmc_x = wm->win_x[wid] + 2;
    g_wmc_y = wm->win_y[wid] + WM_TITLE_H;
    g_wmc_w = wm->win_w[wid] - 4;
    g_wmc_h = wm->win_h[wid] - WM_TITLE_H - 2;
}

static void wm_set_title(int wid, const char *title) {
    wm_state_t *wm = wm_ensure_init();
    if (wid < 0 || wid >= WM_MAX_WINS || !wm->win_used[wid]) return;
    kstat(KSTAT_IRQ_MASK, 0, 0);
    wm_strncpy(&wm->win_title[wid * 20], title ? title : "App", 20);
    if (wm->win_chrome_dirty[wid] == 0) wm->win_chrome_dirty[wid] = 2;
    wm->dirty_bar = 1;
    kstat(KSTAT_IRQ_UNMASK, 0, 0);
}

static int wm_width(void)           { return g_wmc_w; }
static int wm_height(void)          { return g_wmc_h; }
static int wm_skip_draw(void)       { return g_wmc_skip; }
static int wm_needs_full_redraw(void) { return g_wmc_need_full; }

static void wm_begin_draw(int wid) {
    wm_state_t *wm = wm_ensure_init();
    g_wmc_locked = 0;
    if (wid < 0 || wid >= WM_MAX_WINS || !wm->win_used[wid]) {
        g_wmc_skip = 1;
        g_wmc_need_full = 0;
        return;
    }
    kstat(KSTAT_IRQ_MASK, 0, 0);
    g_wmc_locked = 1;
    wm_refresh_geom(wid);
    g_wmc_skip = 0;
    g_wmc_need_full = 0;
    if (wm->repaint_idx >= 0) {
        if (wm->repaint_idx < wm->zcount && wid == wm->zorder[wm->repaint_idx]) {
            wm_draw_chrome(wm, wid, (wid == wm->focus_wid) ? 1 : 0);
            wm->win_chrome_dirty[wid] = 0;
            g_wmc_need_full = 1;
        } else {
            g_wmc_skip = 1;
        }
        return;
    }
    int preempt = kstat(KSTAT_PREEMPT_ACTIVE, 0, 0);
    if (preempt && wid != wm->focus_wid) {
        if (wm_is_occluded(wm, wid)) {
            g_wmc_skip = 1;
            return;
        }
        if (wm->win_chrome_dirty[wid] == 1) {
            wm_draw_chrome(wm, wid, 0);
            g_wmc_need_full = 1;
        } else if (wm->win_chrome_dirty[wid] == 2) {
            wm_draw_titlebar(wm, wid, 0);
        }
        wm->win_chrome_dirty[wid] = 0;
        return;
    }
    if (wm->dirty_bg) {
        if (wm->zcount == 1 && wm->drag_old_w > 0) {
            int ox = wm->drag_old_x, oy = wm->drag_old_y;
            int ow = wm->drag_old_w + 3, oh = wm->drag_old_h + 3;
            if (oy < wm->bar_h) { oh -= (wm->bar_h - oy); oy = wm->bar_h; }
            if (ox < 0) { ow += ox; ox = 0; }
            if (ow > 0 && oh > 0) gfx_rect(ox, oy, ow, oh, wm->col_bg);
            wm->drag_old_w = 0;
            wm->drag_old_h = 0;
            if (wm->dirty_bar) {
                wm_draw_topbar(wm, wid);
                wm->dirty_bar = 0;
            }
        } else {
            wm_draw_desktop_bg(wm, wid);
            wm->dirty_bar = 0;
            wm->drag_old_w = 0;
            wm->drag_old_h = 0;
        }
        wm->dirty_bg = 0;
        wm->win_chrome_dirty[wid] = 1;
    } else if (wm->dirty_bar) {
        wm_draw_topbar(wm, wid);
        wm->dirty_bar = 0;
    }
    if (wm->win_chrome_dirty[wid] == 1) {
        wm_draw_chrome(wm, wid, 1);
        g_wmc_need_full = 1;
        wm->win_chrome_dirty[wid] = 0;
    } else if (wm->win_chrome_dirty[wid] == 2) {
        wm_draw_titlebar(wm, wid, 1);
        wm->win_chrome_dirty[wid] = 0;
    }
}

static void wm_end_draw(int wid) {
    wm_state_t *wm = wm_ensure_init();
    if (wid < 0 || wid >= WM_MAX_WINS || !wm->win_used[wid]) {
        g_wmc_skip = 0;
        if (g_wmc_locked) { g_wmc_locked = 0; kstat(KSTAT_IRQ_UNMASK, 0, 0); }
        return;
    }
    if (g_wmc_skip) {
        g_wmc_skip = 0;
        if (g_wmc_locked) { g_wmc_locked = 0; kstat(KSTAT_IRQ_UNMASK, 0, 0); }
        return;
    }
    int preempt = kstat(KSTAT_PREEMPT_ACTIVE, 0, 0);
    if (wm->repaint_idx >= 0 && wm->repaint_idx < wm->zcount && wid == wm->zorder[wm->repaint_idx]) {
        if (wid == wm->focus_wid) wm_draw_grip(wm, wid);
        wm->repaint_idx++;
        if (wm->repaint_idx < wm->zcount) {
            gfx_flush();
            wm->win_pending_ev[wm->zorder[wm->repaint_idx]] = (8 << 24); /* WM_EV_REDRAW */
        } else {
            wm->repaint_idx = -1;
            gfx_present();
        }
    } else {
        if (!preempt || wid == wm->focus_wid) wm_draw_grip(wm, wid);
        gfx_present();
    }
    if (g_wmc_locked) { g_wmc_locked = 0; kstat(KSTAT_IRQ_UNMASK, 0, 0); }
}

/* Caller holds the WM lock. Keep slow clients from blocking desktop input. */
static void wm_queue_event(wm_state_t *wm, int wid, int ev) {
    if (!ev || wid < 0 || wid >= WM_MAX_WINS || !wm->win_used[wid]) return;
    int count = wm->win_event_count[wid], head = wm->win_event_head[wid];
    if ((ev >> 24) == WM_EV_CLOSE) {
        wm->win_pending_ev[wid] = ev;
        wm->win_event_count[wid] = 0;
        return;
    }
    int last = wid * 8 + ((head + count - 1) & 7);
    if (count && (ev >> 24) == WM_EV_MOUSE_MOVE && (wm->win_events[last] >> 24) == WM_EV_MOUSE_MOVE) {
        wm->win_events[last] = ev;
    } else if (count < 8) {
        wm->win_events[wid * 8 + ((head + count) & 7)] = ev;
        wm->win_event_count[wid] = count + 1;
    }
}
static int wm_queued_event(wm_state_t *wm, int wid) {
    if (!wm->win_event_count[wid]) return 0;
    int head = wm->win_event_head[wid];
    int ev = wm->win_events[wid * 8 + head];
    wm->win_event_head[wid] = (head + 1) & 7;
    wm->win_event_count[wid]--;
    return ev;
}
static int wm_desktop_active(wm_state_t *wm) {
    return wm->desktop_pid > 0 && kill(wm->desktop_pid, 0) == 0;
}
static int wm_wait_event(int wid) {
    wm_state_t *wm = wm_ensure_init();
    if (wid < 0 || wid >= WM_MAX_WINS || !wm->win_used[wid]) return WM_EV_NONE;
    while (1) {
        kstat(KSTAT_IRQ_MASK, 0, 0);
        wm_prune_dead(wm, 0);
        if (wm->win_pending_ev[wid] != 0) {
            int pev = wm->win_pending_ev[wid];
            wm->win_pending_ev[wid] = 0;
            kstat(KSTAT_IRQ_UNMASK, 0, 0);
            return pev;
        }
        int queued = wm_queued_event(wm, wid);
        if (queued) { kstat(KSTAT_IRQ_UNMASK, 0, 0); return queued; }
        if (wm_desktop_active(wm)) {
            kstat(KSTAT_IRQ_UNMASK, 0, 0);
            usleep(4000);
            continue;
        }
        int preempt = kstat(KSTAT_PREEMPT_ACTIVE, 0, 0);
        if (!preempt) {
            int raw = wm_ps2_next(wm, 1);
            int out = wm_filter_client_event(wm, wid, raw);
            kstat(KSTAT_IRQ_UNMASK, 0, 0);
            if (out != 0) return out;
        } else if (wid == wm->focus_wid) {
            int raw = wm_ps2_next(wm, 0);
            if (raw != 0) {
                int out = wm_filter_client_event(wm, wid, raw);
                kstat(KSTAT_IRQ_UNMASK, 0, 0);
                if (out != 0) return out;
            } else {
                kstat(KSTAT_IRQ_UNMASK, 0, 0);
                usleep(4000);
            }
        } else {
            kstat(KSTAT_IRQ_UNMASK, 0, 0);
            usleep(12000);
        }
    }
}

static int wm_poll_event(int wid) {
    wm_state_t *wm = wm_ensure_init();
    if (wid < 0 || wid >= WM_MAX_WINS || !wm->win_used[wid]) return WM_EV_NONE;
    kstat(KSTAT_IRQ_MASK, 0, 0);
    wm_prune_dead(wm, 0);
    if (wm->win_pending_ev[wid] != 0) {
        int pev = wm->win_pending_ev[wid];
        wm->win_pending_ev[wid] = 0;
        kstat(KSTAT_IRQ_UNMASK, 0, 0);
        return pev;
    }
    int queued = wm_queued_event(wm, wid);
    if (queued || wm_desktop_active(wm)) {
        kstat(KSTAT_IRQ_UNMASK, 0, 0);
        return queued;
    }
    int preempt = kstat(KSTAT_PREEMPT_ACTIVE, 0, 0);
    if (!preempt || wid == wm->focus_wid) {
        int raw;
        while ((raw = wm_ps2_next(wm, 0)) != 0) {
            int out = wm_filter_client_event(wm, wid, raw);
            if (out != 0) { kstat(KSTAT_IRQ_UNMASK, 0, 0); return out; }
        }
    }
    kstat(KSTAT_IRQ_UNMASK, 0, 0);
    return WM_EV_NONE;
}

static void wm_panel_reset(const char *title) {
    wm_state_t *wm = wm_ensure_init();
    kstat(KSTAT_IRQ_MASK, 0, 0);
    wm->panel_count = 0;
    if (title) wm_strncpy(wm->panel_title, title, 16);
    else wm->panel_title[0] = 0;
    wm->dirty_bar = 1;
    kstat(KSTAT_IRQ_UNMASK, 0, 0);
}

static void wm_panel_add(const char *label, const char *cmd) {
    wm_state_t *wm = wm_ensure_init();
    kstat(KSTAT_IRQ_MASK, 0, 0);
    if (wm->panel_count < WM_MAX_PANEL && label && cmd) {
        wm_strncpy(&wm->panel_lbl[wm->panel_count * 12], label, 12);
        wm_strncpy(&wm->panel_cmd[wm->panel_count * 32], cmd, 32);
        wm->panel_count++;
        wm->dirty_bar = 1;
    }
    kstat(KSTAT_IRQ_UNMASK, 0, 0);
}

/* Window-relative clipped drawing primitives */
static void wm_clear(int col) {
    if (g_wmc_skip) return;
    gfx_rect(g_wmc_x, g_wmc_y, g_wmc_w, g_wmc_h, col);
}

static void wm_rect(int x, int y, int w, int h, int col) {
    if (g_wmc_skip) return;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > g_wmc_w) w = g_wmc_w - x;
    if (y + h > g_wmc_h) h = g_wmc_h - y;
    if (w > 0 && h > 0) gfx_rect(g_wmc_x + x, g_wmc_y + y, w, h, col);
}

static void wm_box(int x, int y, int w, int h, int col) {
    if (g_wmc_skip || w <= 0 || h <= 0) return;
    if (x >= 0 && y >= 0 && x + w <= g_wmc_w && y + h <= g_wmc_h) {
        gfx_box(g_wmc_x + x, g_wmc_y + y, w, h, col);
        return;
    }
    wm_rect(x, y, w, 1, col);
    if (h > 1) wm_rect(x, y + h - 1, w, 1, col);
    if (h > 2) {
        wm_rect(x, y + 1, 1, h - 2, col);
        if (w > 1) wm_rect(x + w - 1, y + 1, 1, h - 2, col);
    }
}

static void wm_text_n(int x, int y, const char *s, int len, int fg, int bg) {
    if (g_wmc_skip || !s || len <= 0 || y < 0 || y + 8 > g_wmc_h) return;
    if (x < 0) {
        int skip = (-x + 7) >> 3;
        if (skip >= len) return;
        s += skip;
        len -= skip;
        x += skip * 8;
    }
    if (x >= g_wmc_w) return;
    int maxc = (g_wmc_w - x) >> 3;
    if (maxc <= 0) return;
    if (len > maxc) len = maxc;
    gfx_text_n(g_wmc_x + x, g_wmc_y + y, s, len, fg, bg);
}

static void wm_text(int x, int y, const char *s, int fg, int bg) {
    if (g_wmc_skip || !s) return;
    int len = 0;
    while (s[len]) len++;
    wm_text_n(x, y, s, len, fg, bg);
}

static void wm_char(int x, int y, int ch, int fg, int bg) {
    if (g_wmc_skip || x < 0 || y < 0 || x + 8 > g_wmc_w || y + 8 > g_wmc_h) return;
    gfx_char(g_wmc_x + x, g_wmc_y + y, ch, fg, bg);
}

static void wm_int(int x, int y, int v, int fg, int bg) {
    if (g_wmc_skip) return;
    char buf[26];
    int len = gfx_fmt_int(v, buf);
    wm_text_n(x, y, buf, len, fg, bg);
}

#endif
