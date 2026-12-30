/* ============================================================================
 * MAYNIX Standalone Windowed System Monitor (`apps/sysmon.c` -> `/bin/sysmon`)
 *   Uses `<libc/wm.h>` + `SYS_SYSINFO` (`hwinfo`) inside a draggable WM window.
 * ============================================================================ */

#include "../include/libc/wm.h"
#include "../include/maynix/hwinfo.h"

static hwinfo_t g_hw;
static int g_full_redraw;
static int g_last_used_blks;
static int g_last_total_blks;
static int g_last_core_st[16];

static void draw_core_boxes(int wht) {
    int c;
    for (c = 0; c < g_hw.n_cores && c < 16; c++) {
        int ci[2];
        ci[0] = 0; ci[1] = 0;
        kstat(KSTAT_CORE_INFO, c, (int)ci);
        int st = ci[0];
        if (!g_full_redraw && st == g_last_core_st[c]) continue;
        g_last_core_st[c] = st;
        int cx = 12 + (c & 7) * 32;
        int cy = 66 + (c >> 3) * 18;
        int cc = (c == 0) ? rgb(56, 128, 220)
               : (st == 3) ? rgb(44, 192, 108)
               : rgb(52, 68, 92);
        wm_rect(cx, cy, 26, 13, cc);
        wm_int(cx + 4, cy + 3, c, wht, cc);
    }
}

static void draw_bar(int x, int y, int w, int h, int used, int total, int col) {
    wm_rect(x, y, w, h, rgb(12, 18, 28));
    wm_box(x, y, w, h, rgb(68, 96, 140));
    if (total > 0 && used > 0) {
        int fw = sdiv(used * (w - 2), total);
        if (fw > w - 2) fw = w - 2;
        if (fw > 0) wm_rect(x + 1, y + 1, fw, h - 2, col);
    }
}

static void sys_draw(int wid) {
    wm_begin_draw(wid);
    if (wm_skip_draw()) { wm_end_draw(wid); return; }
    hwinfo((int)&g_hw);
    int w = wm_width();
    int bg  = rgb(16, 24, 38);
    int wht = rgb(242, 248, 255);
    int grn = rgb(100, 248, 164);
    int ylw = rgb(255, 220, 96);
    int lbl = rgb(165, 192, 224);

    if (wm_needs_full_redraw()) g_full_redraw = 1;

    if (g_full_redraw) {
        wm_clear(bg);
        wm_text(12, 10, "CPU & MEMORY", ylw, bg);
        wm_text(12, 28, "Arch :", lbl, bg);
        wm_text(72, 28, (g_hw.arch_bits == 64) ? "MAYN64" : "MAYN32", grn, bg);
        wm_text(150, 28, "Cores:", lbl, bg);
        wm_int(206, 28, g_hw.n_cores, wht, bg);

        wm_text(12, 46, "SHRAM:", lbl, bg);
        if (g_hw.shram_words >= 1048576) {
            wm_int(72, 46, g_hw.shram_words >> 20, grn, bg);
            wm_text(110, 46, "Mw", grn, bg);
        } else {
            wm_int(72, 46, g_hw.shram_words >> 10, grn, bg);
            wm_text(110, 46, "Kw", grn, bg);
        }
        wm_text(150, 46, "LRAM:", lbl, bg);
        wm_int(198, 46, g_hw.lram_words >> 10, wht, bg);
        wm_text(224, 46, "Kw/c", wht, bg);

        draw_core_boxes(wht);

        wm_text(12, 110, "TILES", ylw, bg);
        wm_text(12, 128, "DIV:", lbl, bg);  wm_int(50, 128, g_hw.n_divs, wht, bg);
        wm_text(86, 128, "FPU:", lbl, bg);  wm_int(124, 128, g_hw.n_fpus, wht, bg);
        wm_text(160, 128, "XALU:", lbl, bg); wm_int(206, 128, g_hw.n_xalus, wht, bg);
        wm_text(12, 146, "MBOX:", lbl, bg); wm_int(58, 146, g_hw.n_mailboxes, wht, bg);
        wm_text(94, 146, "UART:", lbl, bg); wm_int(140, 146, g_hw.n_uarts, wht, bg);
        wm_text(176, 146, "DISK:", lbl, bg); wm_int(222, 146, g_hw.n_blks, wht, bg);

        wm_text(12, 174, "MFS3 STORAGE", ylw, bg);
        wm_int(12, 192, g_hw.mfs_used_blks, wht, bg);
        wm_text(62, 192, "/", lbl, bg);
        wm_int(76, 192, g_hw.mfs_total_blks, grn, bg);
        wm_text(132, 192, "blks (", lbl, bg);
        wm_int(180, 192, g_hw.mfs_total_blks >> 2, ylw, bg);
        wm_text(222, 192, "Kw)", lbl, bg);
        draw_bar(12, 210, w - 24, 18, g_hw.mfs_used_blks, g_hw.mfs_total_blks, rgb(56, 168, 235));

        wm_text(12, 240, "Cycles:", lbl, bg);
        wm_int(76, 240, ticks(), grn, bg);
        g_full_redraw = 0;
        g_last_used_blks = g_hw.mfs_used_blks;
        g_last_total_blks = g_hw.mfs_total_blks;
    } else {
        draw_core_boxes(wht);
        if (g_hw.mfs_used_blks != g_last_used_blks || g_hw.mfs_total_blks != g_last_total_blks) {
            wm_rect(12, 191, 48, 10, bg);
            wm_int(12, 192, g_hw.mfs_used_blks, wht, bg);
            wm_rect(76, 191, 52, 10, bg);
            wm_int(76, 192, g_hw.mfs_total_blks, grn, bg);
            draw_bar(12, 210, w - 24, 18, g_hw.mfs_used_blks, g_hw.mfs_total_blks, rgb(56, 168, 235));
            g_last_used_blks = g_hw.mfs_used_blks;
            g_last_total_blks = g_hw.mfs_total_blks;
        }
        wm_rect(76, 239, w - 84, 10, bg);
        wm_int(76, 240, ticks(), grn, bg);
    }
    wm_end_draw(wid);
}

int main(void) {
    int demo = 0;
    if (sys_argc() > 1) {
        char *a1 = (char *)sys_argv(1);
        if (a1 && a1[0] == '-' && a1[1] == 'd') demo = 1;
    }

    int wid = wm_create("System Monitor", 340, 290);
    if (wid < 0) return 1;

    g_full_redraw = 1;
    sys_draw(wid);
    if (demo) {
        puts("sysmon: windowed <libc/wm.h> demo frame OK\n");
        wm_destroy(wid);
        return 0;
    }

    int last_t = ticks();
    while (1) {
        int ev = wm_poll_event(wid);
        if (ev == 0) {
            int now = ticks();
            if (now - last_t > 200000) {
                last_t = now;
                sys_draw(wid);
            } else {
                usleep(20000);
            }
            continue;
        }
        int et = ev_type(ev);
        if (et == WM_EV_CLOSE) break;
        if (et == WM_EV_REDRAW || et == WM_EV_MOUSE_DOWN) {
            if (et == WM_EV_REDRAW) g_full_redraw = 1;
            sys_draw(wid);
            continue;
        }
        if (et == WM_EV_KEY) {
            int k = ev_key(ev);
            if (k == 'q' || k == 'Q' || k == KEY_ESC) break;
            sys_draw(wid);
        }
    }
    wm_destroy(wid);
    return 0;
}
