/* ============================================================================
 * MAYNIX Standalone Graphical System Monitor (`apps/sysmon.c` -> `/bin/sysmon`)
 *   Queries live hardware topology via SYS_SYSINFO (`hwinfo`) and renders
 *   CPU cores, RAM capacity, compute tile pools, and MFS3 storage meters.
 *   Controls: R / Click = Refresh, Q / ESC = Quit
 * ============================================================================ */

#include "../include/libc/gfx.h"
#include "../include/maynix/hwinfo.h"

#define W_SCR 640
#define H_SCR 480
#define HUD_H 28

static hwinfo_t g_hw;

static void draw_bar(int x, int y, int w, int h, int used, int total, int col) {
    gfx_rect(x, y, w, h, rgb(12, 18, 28));
    gfx_box(x, y, w, h, rgb(68, 96, 140));
    if (total > 0 && used > 0) {
        int fw = sdiv(used * (w - 2), total);
        if (fw > w - 2) fw = w - 2;
        if (fw > 0) gfx_rect(x + 1, y + 1, fw, h - 2, col);
    }
}

static void sys_draw(void) {
    hwinfo((int)&g_hw);
    int c_bg  = rgb(14, 20, 32);
    int c_hud = rgb(24, 38, 60);
    int c_pan = rgb(22, 32, 50);
    int c_wht = rgb(242, 248, 255);
    int c_grn = rgb(100, 248, 164);
    int c_ylw = rgb(255, 220, 96);

    gfx_clear(c_bg);
    gfx_rect(0, 0, W_SCR, HUD_H, c_hud);
    gfx_text(12, 10, "MAYNIX SYSTEM MONITOR", c_grn, c_hud);
    gfx_text(420, 10, "R/Click:Refresh  Q/ESC:Quit", rgb(180, 204, 230), c_hud);

    /* Panel 1: CPU & Memory */
    gfx_rect(18, 44, 294, 186, c_pan);
    gfx_box(18, 44, 294, 186, rgb(64, 104, 166));
    gfx_text(30, 56, "PROCESSOR & MEMORY", c_ylw, c_pan);
    gfx_text(30, 80, "Architecture :", rgb(170, 195, 225), c_pan);
    gfx_text(152, 80, (g_hw.arch_bits == 64) ? "MAYN64" : "MAYN32", c_grn, c_pan);
    gfx_text(30, 102, "SMP Cores    :", rgb(170, 195, 225), c_pan);
    gfx_int(152, 102, g_hw.n_cores, c_wht, c_pan);
    gfx_text(30, 124, "LRAM / Core  :", rgb(170, 195, 225), c_pan);
    gfx_int(152, 124, g_hw.lram_words >> 10, c_wht, c_pan);
    gfx_text(184, 124, "Kw", c_wht, c_pan);
    gfx_text(30, 146, "Shared RAM   :", rgb(170, 195, 225), c_pan);
    if (g_hw.shram_words >= 1048576) {
        gfx_int(152, 146, g_hw.shram_words >> 20, c_grn, c_pan);
        gfx_text(192, 146, "Mw", c_grn, c_pan);
    } else {
        gfx_int(152, 146, g_hw.shram_words >> 10, c_grn, c_pan);
        gfx_text(192, 146, "Kw", c_grn, c_pan);
    }
    gfx_text(30, 174, "Core Grid:", rgb(170, 195, 225), c_pan);
    int c;
    for (c = 0; c < g_hw.n_cores && c < 16; c++) {
        int cx = 30 + (c & 7) * 32;
        int cy = 190 + (c >> 3) * 18;
        int cc = (c == 0) ? rgb(56, 128, 220) : rgb(44, 152, 92);
        gfx_rect(cx, cy, 26, 13, cc);
        gfx_int(cx + 4, cy + 3, c, c_wht, cc);
    }

    /* Panel 2: Compute & I/O Tiles */
    gfx_rect(328, 44, 294, 186, c_pan);
    gfx_box(328, 44, 294, 186, rgb(64, 104, 166));
    gfx_text(340, 56, "COMPUTE & I/O TILES", c_ylw, c_pan);
    gfx_text(340, 80,  "Dividers (0x600):", rgb(170, 195, 225), c_pan);
    gfx_int(490, 80, g_hw.n_divs, c_wht, c_pan);
    gfx_text(340, 100, "FPUs     (0x700):", rgb(170, 195, 225), c_pan);
    gfx_int(490, 100, g_hw.n_fpus, c_wht, c_pan);
    gfx_text(340, 120, "XALUs    (0xA00):", rgb(170, 195, 225), c_pan);
    gfx_int(490, 120, g_hw.n_xalus, c_wht, c_pan);
    gfx_text(340, 140, "Mailboxes(0x200):", rgb(170, 195, 225), c_pan);
    gfx_int(490, 140, g_hw.n_mailboxes, c_wht, c_pan);
    gfx_text(340, 160, "UARTs    (0x300):", rgb(170, 195, 225), c_pan);
    gfx_int(490, 160, g_hw.n_uarts, c_wht, c_pan);
    gfx_text(340, 180, "Disks    (0x400):", rgb(170, 195, 225), c_pan);
    gfx_int(490, 180, g_hw.n_blks, c_wht, c_pan);
    gfx_text(340, 200, "Display  (0x800):", rgb(170, 195, 225), c_pan);
    gfx_int(490, 200, g_hw.fb_w, c_grn, c_pan);
    gfx_char(520, 200, 'x', c_wht, c_pan);
    gfx_int(530, 200, g_hw.fb_h, c_grn, c_pan);

    /* Panel 3: MFS3 Storage & Uptime */
    gfx_rect(18, 246, 604, 190, c_pan);
    gfx_box(18, 246, 604, 190, rgb(64, 104, 166));
    gfx_text(30, 260, "MFS3 BLOCK DISK STORAGE", c_ylw, c_pan);
    gfx_text(30, 286, "Used Blocks :", rgb(170, 195, 225), c_pan);
    gfx_int(146, 286, g_hw.mfs_used_blks, c_wht, c_pan);
    gfx_text(210, 286, "/ Total:", rgb(170, 195, 225), c_pan);
    gfx_int(280, 286, g_hw.mfs_total_blks, c_grn, c_pan);
    gfx_text(350, 286, "Capacity:", rgb(170, 195, 225), c_pan);
    gfx_int(430, 286, g_hw.mfs_total_blks >> 2, c_ylw, c_pan);
    gfx_text(476, 286, "Kw", c_ylw, c_pan);
    draw_bar(30, 310, 578, 22, g_hw.mfs_used_blks, g_hw.mfs_total_blks, rgb(56, 168, 235));

    gfx_text(30, 356, "Hardware Cycle Counter:", rgb(170, 195, 225), c_pan);
    gfx_int(224, 356, ticks(), c_grn, c_pan);
    gfx_text(30, 386, "Standalone MEX2 App (/bin/sysmon) - zero kernel LRAM footprint", rgb(150, 180, 215), c_pan);

    gfx_present();
}

int main(void) {
    int demo = 0;
    if (sys_argc() > 1) {
        char *a1 = (char *)sys_argv(1);
        if (a1 && a1[0] == '-' && a1[1] == 'd') demo = 1;
    }

    if (gfx_width() < W_SCR || gfx_height() < H_SCR) gfx_set_mode(W_SCR, H_SCR);
    if (demo) {
        sys_draw();
        puts("sysmon: 640x480 demo frame OK\n");
        return 0;
    }

    sys_draw();
    while (1) {
        int ev = ps2_wait();
        int et = ev_type(ev);
        if (et == EV_QUIT) return 0;
        if (et == EV_KEY_DOWN) {
            int k = ev_key(ev);
            if (k == 'q' || k == 'Q' || k == KEY_ESC) return 0;
            if (k == 'r' || k == 'R' || k == ' ') sys_draw();
        } else if (et == EV_MOUSE_DOWN) {
            sys_draw();
        }
    }
    return 0;
}
