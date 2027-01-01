/* ============================================================================
 * MAYNIX Desktop Environment (`apps/mde.c` -> `/bin/mde`)
 *
 *   Standalone, config-driven desktop shell decoupled from the Window Manager!
 *   - Reads visual theme & resolution from `/etc/wm.conf`
 *   - Reads panel buttons, app menu entries, and `autodiscover=1` from
 *     `/etc/mde.conf`
 *   - When `autodiscover=1`, automatically scans `/bin` via `readdir_at()` and
 *     adds any newly installed executables to the APPS launcher menu!
 *   - Launches apps via POSIX `system(cmd)` (SYS_SH_EXEC = 40)
 * ============================================================================ */

#include "../include/libc/wm.h"

#define MAX_PANEL  8
#define MAX_MENU   16
#define LBL_STRIDE 16
#define CMD_STRIDE 48

static int  g_w;
static int  g_h;
static int  g_bar_h;
static int  g_col_bg;
static int  g_col_bar;
static int  g_col_acc;
static int  g_autodiscover;
static int  g_menu_open;
static char g_title[16];

static int  g_npanel;
static char g_panel_lbl[MAX_PANEL * LBL_STRIDE];
static char g_panel_cmd[MAX_PANEL * CMD_STRIDE];

static int  g_nmenu;
static char g_menu_lbl[MAX_MENU * LBL_STRIDE];
static char g_menu_cmd[MAX_MENU * CMD_STRIDE];

static char g_cfg_buf[1024];

static int m_strlen(const char *s) { int n = 0; while (s[n]) n++; return n; }

static int m_strcmp(const char *a, const char *b) {
    int i = 0;
    while (a[i] && b[i] && a[i] == b[i]) i++;
    return a[i] - b[i];
}

static int m_strncmp(const char *a, const char *b, int n) {
    int i;
    for (i = 0; i < n; i++) {
        if (a[i] != b[i] || a[i] == 0) return a[i] - b[i];
    }
    return 0;
}

static void m_strncpy(char *dst, const char *src, int cap) {
    int i = 0;
    while (i < cap - 1 && src[i]) { dst[i] = src[i]; i++; }
    dst[i] = 0;
}

static int m_parse_int(const char *s) {
    int i = 0, base = 10, val = 0;
    while (s[i] == ' ' || s[i] == '\t') i++;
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
    return val;
}

static int m_cmd_matches_bin(const char *cmd, const char *name) {
    /* Match "/bin/<name>" or "/bin/<name> ..." */
    if (m_strncmp(cmd, "/bin/", 5) != 0) return 0;
    int nlen = m_strlen(name);
    if (m_strncmp(cmd + 5, name, nlen) != 0) return 0;
    char next = cmd[5 + nlen];
    return next == 0 || next == ' ';
}

static int m_already_listed(const char *name) {
    int i;
    for (i = 0; i < g_npanel; i++) {
        if (m_cmd_matches_bin(&g_panel_cmd[i * CMD_STRIDE], name)) return 1;
    }
    for (i = 0; i < g_nmenu; i++) {
        if (m_cmd_matches_bin(&g_menu_cmd[i * CMD_STRIDE], name)) return 1;
    }
    return 0;
}

static void m_add_panel(const char *spec) {
    if (g_npanel >= MAX_PANEL) return;
    int colon = -1, i = 0;
    while (spec[i]) { if (spec[i] == ':') { colon = i; break; } i++; }
    if (colon <= 0) return;
    char *lbl = &g_panel_lbl[g_npanel * LBL_STRIDE];
    char *cmd = &g_panel_cmd[g_npanel * CMD_STRIDE];
    int k = 0;
    while (k < colon && k < LBL_STRIDE - 1) { lbl[k] = spec[k]; k++; }
    lbl[k] = 0;
    m_strncpy(cmd, spec + colon + 1, CMD_STRIDE);
    g_npanel++;
}

static void m_add_menu(const char *spec) {
    if (g_nmenu >= MAX_MENU) return;
    int colon = -1, i = 0;
    while (spec[i]) { if (spec[i] == ':') { colon = i; break; } i++; }
    if (colon <= 0) return;
    char *lbl = &g_menu_lbl[g_nmenu * LBL_STRIDE];
    char *cmd = &g_menu_cmd[g_nmenu * CMD_STRIDE];
    int k = 0;
    while (k < colon && k < LBL_STRIDE - 1) { lbl[k] = spec[k]; k++; }
    lbl[k] = 0;
    m_strncpy(cmd, spec + colon + 1, CMD_STRIDE);
    g_nmenu++;
}

static void m_load_wm_conf(void) {
    g_w       = 640;
    g_h       = 480;
    g_bar_h   = 22;
    g_col_bg  = rgb(16, 24, 40);
    g_col_bar = rgb(27, 42, 68);
    g_col_acc = rgb(56, 116, 203);

    int fd = open("/etc/wm.conf", 0);
    if (fd < 0) return;
    int n = read(fd, g_cfg_buf, 511);
    close(fd);
    if (n <= 0) return;
    g_cfg_buf[n] = 0;

    int i = 0;
    while (i < n) {
        char ln[64]; int k = 0;
        while (i < n && g_cfg_buf[i] != '\n' && k < 63) ln[k++] = g_cfg_buf[i++];
        if (i < n && g_cfg_buf[i] == '\n') i++;
        ln[k] = 0;
        if (m_strncmp(ln, "width=", 6) == 0)        g_w = m_parse_int(ln + 6);
        else if (m_strncmp(ln, "height=", 7) == 0)  g_h = m_parse_int(ln + 7);
        else if (m_strncmp(ln, "taskbar=", 8) == 0) g_bar_h = m_parse_int(ln + 8);
        else if (m_strncmp(ln, "bg=", 3) == 0)      g_col_bg = m_parse_int(ln + 3);
        else if (m_strncmp(ln, "bar=", 4) == 0)     g_col_bar = m_parse_int(ln + 4);
        else if (m_strncmp(ln, "accent=", 7) == 0)  g_col_acc = m_parse_int(ln + 7);
    }
    if (g_w < 256) g_w = 256;
    if (g_h < 192) g_h = 192;
    if (g_bar_h < 16 || g_bar_h > 32) g_bar_h = 22;
}

static void m_autodiscover_bins(void) {
    int idx = 0;
    char name[32];
    while (idx < 64 && g_nmenu < MAX_MENU) {
        int r = readdir_at("/bin", idx, name, 0);
        if (r < 0) break;
        idx++;
        int sz = (r >> 3) & 0xFFFF;
        if (sz < 16) continue; /* skip 4-word CLI coreutil stubs */
        if (m_strcmp(name, "mde") == 0) continue;
        if (m_strcmp(name, "wm") == 0) continue;
        if (m_strcmp(name, "gui") == 0) continue;
        if (m_strcmp(name, "sh") == 0) continue;
        if (m_already_listed(name)) continue;
        char *lbl = &g_menu_lbl[g_nmenu * LBL_STRIDE];
        char *cmd = &g_menu_cmd[g_nmenu * CMD_STRIDE];
        m_strncpy(lbl, name, LBL_STRIDE);
        m_strncpy(cmd, "/bin/", CMD_STRIDE);
        int p = 5, j = 0;
        while (name[j] && p < CMD_STRIDE - 1) cmd[p++] = name[j++];
        cmd[p] = 0;
        g_nmenu++;
    }
}

static void m_load_mde_conf(void) {
    m_strncpy(g_title, "MDE", 16);
    g_autodiscover = 1;
    g_npanel = 0;
    g_nmenu = 0;

    int fd = open("/etc/mde.conf", 0);
    if (fd >= 0) {
        int n = read(fd, g_cfg_buf, 1023);
        close(fd);
        if (n > 0) {
            g_cfg_buf[n] = 0;
            int i = 0;
            while (i < n) {
                char ln[80]; int k = 0;
                while (i < n && g_cfg_buf[i] != '\n' && k < 79) ln[k++] = g_cfg_buf[i++];
                if (i < n && g_cfg_buf[i] == '\n') i++;
                ln[k] = 0;
                if (ln[0] == 0 || ln[0] == '#') continue;
                if (m_strncmp(ln, "title=", 6) == 0) m_strncpy(g_title, ln + 6, 16);
                else if (m_strncmp(ln, "autodiscover=", 13) == 0) g_autodiscover = m_parse_int(ln + 13);
                else if (m_strncmp(ln, "panel=", 6) == 0) m_add_panel(ln + 6);
                else if (m_strncmp(ln, "menu=", 5) == 0)  m_add_menu(ln + 5);
            }
        }
    }
    if (g_autodiscover) m_autodiscover_bins();
}

static int m_panel_start_x(void) {
    int tx = 12 + m_strlen(g_title) * 8 + 8;
    return (tx < 56) ? 56 : tx;
}

static void m_draw_apps_btn(int apps_x) {
    int apps_col = g_menu_open ? g_col_acc : rgb(42, 124, 68);
    gfx_rect(apps_x, 3, 44, 16, apps_col);
    gfx_text(apps_x + 6, 7, "APPS", rgb(245, 250, 255), apps_col);
}

static void m_draw_footer(void) {
    gfx_text(14, g_h - 20, "MDE (MAYNIX Desktop Environment) - Config: /etc/mde.conf + /bin scan",
             rgb(112, 144, 184), g_col_bg);
}

static void m_draw_menu_area(int apps_x) {
    if (g_nmenu <= 0) return;
    int mw = 136;
    int mh = g_nmenu * 18 + 8;
    int mx = apps_x;
    if (mx + mw > g_w - 4) mx = g_w - mw - 4;
    int my = g_bar_h + 2;
    if (g_menu_open) {
        int mbg = rgb(24, 38, 60);
        gfx_rect(mx, my, mw, mh, mbg);
        gfx_box(mx, my, mw, mh, rgb(90, 210, 120));
        int i;
        for (i = 0; i < g_nmenu; i++) {
            int fg = (i & 1) ? rgb(150, 225, 255) : rgb(240, 245, 255);
            gfx_text(mx + 8, my + 6 + i * 18, &g_menu_lbl[i * LBL_STRIDE], fg, mbg);
        }
    } else {
        gfx_rect(mx, my, mw, mh, g_col_bg);
        if (my + mh >= g_h - 24) m_draw_footer();
    }
}

static void m_draw(void) {
    gfx_clear(g_col_bg);

    /* Top MDE Panel */
    gfx_rect(0, 0, g_w, g_bar_h, g_col_bar);
    gfx_rect(0, g_bar_h - 1, g_w, 1, rgb(64, 96, 148));
    gfx_text(8, 7, g_title, rgb(110, 210, 255), g_col_bar);

    int bx = m_panel_start_x();
    int i;
    for (i = 0; i < g_npanel; i++) {
        int col = rgb(44, 72, 114);
        gfx_rect(bx, 3, 44, 16, col);
        gfx_text(bx + 4, 7, &g_panel_lbl[i * LBL_STRIDE], rgb(245, 250, 255), col);
        bx += 48;
    }

    /* Dynamic APPS dropdown button */
    int apps_x = bx;
    m_draw_apps_btn(apps_x);
    bx += 48;

    /* QUIT button */
    gfx_rect(bx, 3, 44, 16, rgb(142, 46, 56));
    gfx_text(bx + 6, 7, "QUIT", rgb(245, 250, 255), rgb(142, 46, 56));

    /* Resolution indicator */
    gfx_int(g_w - 60, 7, g_w, rgb(160, 190, 225), g_col_bar);
    gfx_char(g_w - 36, 7, 'x', rgb(130, 160, 195), g_col_bar);
    gfx_int(g_w - 28, 7, g_h, rgb(160, 190, 225), g_col_bar);

    /* Desktop status footer */
    m_draw_footer();

    /* Dynamic APPS Dropdown Menu */
    if (g_menu_open && g_nmenu > 0) m_draw_menu_area(apps_x);

    gfx_present();
}

static void m_launch(const char *command) {
    int pid = wm_spawn_ex(command, SPAWN_NOWAIT);
    if (pid >= 0) return;
    printf("mde: launch failed (%d): %s\n", pid, command);
    gfx_rect(0, g_h - 24, g_w, 24, g_col_bg);
    gfx_text(8, g_h - 18, "Cannot launch app; close an unused window and retry.",
             rgb(255, 180, 120), g_col_bg);
    gfx_present();
}

int main(void) {
    int demo = 0;
    if (u_argc() > 1) {
        char *a = (char *)u_argv(1);
        if (a && a[0] == '-' && a[1] == 'd') demo = 1;
    }

    if (!demo) {
        /* A supervised restart has already stopped the previous group. */
        kstat(KSTAT_IRQ_MASK, 0, 0);
        wm_state()->inited = 0;
        kstat(KSTAT_IRQ_UNMASK, 0, 0);
    }

    m_load_wm_conf();
    m_load_mde_conf();
    gfx_set_mode(g_w, g_h);
    g_w = gfx_width();
    g_h = gfx_height();

    if (demo) {
        g_menu_open = 1;
        m_draw();
        puts("mde: "); u_putint(g_w); putchar('x'); u_putint(g_h);
        puts(" panel="); u_putint(g_npanel);
        puts(" menu="); u_putint(g_nmenu);
        puts(" autodiscover="); u_putint(g_autodiscover);
        putchar('\n');
        return 0;
    }

    g_menu_open = 0;
    wm_panel_reset(g_title);
    int pi;
    for (pi = 0; pi < g_npanel; pi++) {
        wm_panel_add(&g_panel_lbl[pi * LBL_STRIDE], &g_panel_cmd[pi * CMD_STRIDE]);
    }
    m_draw();

    wm_state_t *wm = wm_ensure_init();
    kstat(KSTAT_IRQ_MASK, 0, 0);
    wm->desktop_pid = getpid();
    kstat(KSTAT_IRQ_UNMASK, 0, 0);
    int last_reap = ticks();
    while (1) {
        if (((ticks() - last_reap) & 0x3FFFFFFF) >= 1000000) {
            int child_status;
            while (waitpid(-1, &child_status, WNOHANG) > 0) {}
            last_reap = ticks();
        }
        /* One consumer routes input to windows. Racing the focused client for
         * the hardware FIFO used to silently eat its keys and mouse clicks. */
        kstat(KSTAT_IRQ_MASK, 0, 0);
        wm_prune_dead(wm, 0);
        int ev = wm_ps2_next(wm, 0);
        int focus = wm->focus_wid;
        int desktop_event = g_menu_open ||
            (ev_type(ev) == EV_MOUSE_DOWN && ev_my(ev) < g_bar_h);
        if (ev && ev_type(ev) != EV_QUIT && focus >= 0 && wm->win_used[focus] && !desktop_event) {
            int out = wm_filter_client_event(wm, focus, ev);
            wm_queue_event(wm, focus, out);
            kstat(KSTAT_IRQ_UNMASK, 0, 0);
            continue;
        }
        kstat(KSTAT_IRQ_UNMASK, 0, 0);
        if (!ev) { usleep(4000); continue; }
        int et = ev_type(ev);
        if (et == EV_QUIT) break;
        if (et == EV_KEY_DOWN) {
            int k = ev_key(ev);
            if (k == KEY_ESC) {
                if (g_menu_open) {
                    int apps_x = m_panel_start_x() + g_npanel * 48;
                    g_menu_open = 0;
                    m_draw_apps_btn(apps_x);
                    m_draw_menu_area(apps_x);
                    gfx_present();
                } else break;
            }
            continue;
        }
        if (et == EV_MOUSE_DOWN) {
            int mx = ev_mx(ev), my = ev_my(ev);
            int pstart = m_panel_start_x();
            int apps_x = pstart + g_npanel * 48;
            int quit_x = apps_x + 48;

            if (g_menu_open && g_nmenu > 0) {
                int mw = 136, mh = g_nmenu * 18 + 8;
                int dx = apps_x;
                if (dx + mw > g_w - 4) dx = g_w - mw - 4;
                int dy = g_bar_h + 2;
                g_menu_open = 0;
                if (mx >= dx && mx < dx + mw && my >= dy && my < dy + mh) {
                    int idx = sdiv(my - dy - 4, 18);
                    if (idx >= 0 && idx < g_nmenu) {
                        m_draw();
                        m_launch(&g_menu_cmd[idx * CMD_STRIDE]);
                        continue;
                    }
                    m_draw();
                    continue;
                }
                m_draw_apps_btn(apps_x);
                m_draw_menu_area(apps_x);
                gfx_present();
            }

            if (my < g_bar_h) {
                if (mx >= quit_x && mx < quit_x + 44) break;
                if (mx >= apps_x && mx < apps_x + 44) {
                    g_menu_open = !g_menu_open;
                    m_draw_apps_btn(apps_x);
                    m_draw_menu_area(apps_x);
                    gfx_present();
                    continue;
                }
                if (mx >= pstart && mx < apps_x) {
                    int bi = sdiv(mx - pstart, 48);
                    if (bi >= 0 && bi < g_npanel) {
                        m_launch(&g_panel_cmd[bi * CMD_STRIDE]);
                    }
                }
            }
        }
    }
    kstat(KSTAT_IRQ_MASK, 0, 0);
    wm->desktop_pid = 0;
    kstat(KSTAT_IRQ_UNMASK, 0, 0);
    wm_panel_reset((const char *)0);
    return 0;
}
