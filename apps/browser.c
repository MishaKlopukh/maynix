/* Small standalone HTTP/HTTPS/HTML browser with TLS 1.3 (RFC 8446). */
#include "../include/libc/wm.h"
#include "../libc/tls.c"
#include "browser_page.h"

#define BR_HISTORY 8
static tls_conn_t g_tls;
static char g_url[BR_URL];
static char g_address[BR_URL];
static char g_history[BR_HISTORY * BR_URL];
static char g_status[96];
static char g_response[BR_DOC + 1024];
static int g_hist_pos = -1;
static int g_hist_count;
static int g_scroll;
static int g_rows;
static int g_focus;
static int g_replace;
static int g_wid;
static int g_cols = 60;
static int g_visible = 20;
static int g_focus_row;

static void browser_draw(void);
static void browser_status(const char *s) { br_copy(g_status, s, 96); }

static int browser_fetch(const char *url) {
    char host[BR_URL], path[BR_URL], req[512];
    int use_tls = br_prefix(url, "https://");
    int scheme_len = use_tls ? 8 : 7;
    int i = scheme_len, h = 0, p = 0, port = use_tls ? 443 : 80, ip = 0, fd, n, total = 0;
    net_req_t rq;
    while (url[i] && url[i] != ':' && url[i] != '/' && url[i] != '?') host[h++] = url[i++];
    host[h] = 0;
    if (!h) { browser_status("Invalid host"); return -1; }
    if (url[i] == ':') {
        port = 0; i++;
        while (url[i] >= '0' && url[i] <= '9') {
            port = port * 10 + url[i++] - '0';
            if (port > 65535) break;
        }
        if (port < 1 || port > 65535 || (url[i] && url[i] != '/' && url[i] != '?')) {
            browser_status("Invalid port"); return -1;
        }
    }
    if (url[i] != '/') path[p++] = '/';
    while (url[i] && url[i] != '#') {
        int c = url[i++];
        if (c <= 32 || c > 126) { browser_status("URL must use escaped ASCII characters"); return -1; }
        path[p++] = c;
    }
    path[p] = 0;
    for (i = 0; host[i]; i++) {
        if (host[i] <= 32 || host[i] > 126 || host[i] == '@') {
            browser_status("Invalid host"); return -1;
        }
    }
    if (_mexe_sys(SYS_NET, NET_OP_DNS, (int)host, (int)&ip) < 0) {
        browser_status("Cannot resolve host"); return -1;
    }
    fd = _mexe_sys(SYS_NET, NET_OP_SOCKET, SOCK_STREAM, 0);
    if (fd < 0) { browser_status("Cannot open socket"); return -1; }
    rq.fd = fd; rq.ip = ip; rq.port = port; rq.buf = 0; rq.len = 0; rq.flags = 0;
    if (_mexe_sys(SYS_NET, NET_OP_CONNECT, (int)&rq, 0) < 0) {
        close(fd); browser_status("Connection failed"); return -1;
    }
    if (use_tls) {
        browser_status("TLS 1.3 handshake..."); browser_draw();
        if (tls_connect(&g_tls, fd, host) != TLS_OK) {
            close(fd); browser_status("TLS handshake failed"); return -1;
        }
    }
    /* All pieces are bounded by BR_URL; req is large enough for both. */
    br_copy(req, "GET ", 512);
    n = 4; br_copy(req + n, path, 512 - n); n += br_len(path);
    br_copy(req + n, " HTTP/1.0\r\nHost: ", 512 - n); n += 17;
    /* Preserve the explicit port in the Host header. */
    i = scheme_len;
    while (url[i] && url[i] != '/' && url[i] != '?') req[n++] = url[i++];
    br_copy(req + n, "\r\nConnection: close\r\nAccept: text/html, text/plain\r\n\r\n", 512 - n);
    n = br_len(req);
    i = 0;
    while (i < n) {
        p = use_tls ? tls_write(&g_tls, (const unsigned char *)(req + i), n - i)
                    : write(fd, req + i, n - i);
        if (p <= 0) {
            if (use_tls) tls_close(&g_tls);
            close(fd); browser_status("Request failed"); return -1;
        }
        i += p;
    }
    while (total < BR_DOC + 1023) {
        n = use_tls ? tls_read(&g_tls, (unsigned char *)(g_response + total), BR_DOC + 1023 - total)
                    : read(fd, g_response + total, BR_DOC + 1023 - total);
        if (n <= 0) break;
        total += n;
    }
    if (use_tls) tls_close(&g_tls);
    close(fd);
    g_response[total] = 0;
    if (!br_prefix(g_response, "HTTP/1.")) { browser_status("Invalid HTTP response"); return -1; }
    i = 0;
    while (g_response[i] && !br_prefix(g_response + i, "\r\n\r\n")) i++;
    if (!g_response[i]) { browser_status("Incomplete or oversized HTTP headers"); return -1; }
    /* Deliberately reject encodings this tiny viewer cannot decode. */
    p = 0; h = 1;
    while (p < i) {
        if (br_prefix(g_response + p, "transfer-encoding:") || br_prefix(g_response + p, "content-encoding:")) {
            browser_status("Unsupported HTTP transfer/content encoding"); return -1;
        }
        if (br_prefix(g_response + p, "content-type:") &&
            !br_prefix(g_response + p, "content-type: text/html")) {
            if (!br_prefix(g_response + p, "content-type: text/plain")) {
                browser_status("Only HTML and plain text pages are supported"); return -1;
            }
            h = 0;
        }
        while (p < i && g_response[p] != '\n') p++;
        p++;
    }
    if (g_response[9] != '2') {
        /* Show the response body (including redirect/error explanations). */
        browser_status("HTTP error or redirect (redirects are not followed)");
    } else browser_status("Done");
    br_copy(br_source, g_response + i + 4, BR_DOC);
    br_parse(url, h);
    if (total == BR_DOC + 1023 || br_len(g_response + i + 4) >= BR_DOC - 1)
        browser_status("Page truncated at browser size limit");
    return 0;
}

static void browser_home(void) {
    br_copy(br_source,
        "<h1>Welcome to Maynix Web</h1><p>A small browser for a small operating system.</p>"
        "<h2>Start browsing</h2><p><a href='http://10.0.2.3/'>MAYN virtual network test page</a></p>"
        "<p><a href='file:///etc/browser.html'>Local browser guide</a></p>"
        "<h2>Controls</h2><p>Click the address bar or press Ctrl+L. Type a URL and press Enter.</p>"
        "<p>Click blue links. Up/Down and Page Up/Down scroll. Tab selects links; Enter opens one.</p>"
        "<p>Toolbar: Back, Forward, Reload, Home. Escape leaves the address bar.</p>"
        "<h2>Supported pages</h2><p>HTTP, HTTPS (TLS 1.3 ChaCha20-Poly1305/X25519), local files, basic HTML and plain text. "
        "No CSS, JavaScript, images or forms. Pages are limited to 8K characters and 16 links.</p>", BR_DOC);
    br_parse("about:home", 1);
    browser_status("Ready - Ctrl+L to enter a URL");
}

static void browser_open(const char *ref, int record) {
    char target[BR_URL];
    int fd, n, total;
    if (br_url("", ref, target) < 0) {
        browser_status("Use http://, https://, file:///path, or about:home");
        return;
    }
    browser_status("Loading..."); browser_draw();
    if (br_eq(target, "about:home")) browser_home();
    else if (br_prefix(target, "file://")) {
        if (target[7] != '/') { browser_status("Local files require file:///path"); return; }
        fd = open(target + 7, 0);
        if (fd < 0) { browser_status("Cannot open local file"); return; }
        total = 0;
        while (total < BR_DOC - 1) {
            n = read(fd, br_source + total, BR_DOC - 1 - total);
            if (n <= 0) break;
            total += n;
        }
        close(fd); br_source[total] = 0;
        n = br_len(target);
        br_parse(target, (n >= 5 && br_eq(target + n - 5, ".html")) ||
                         (n >= 4 && br_eq(target + n - 4, ".htm")));
        browser_status(total == BR_DOC - 1 ? "Page truncated at browser size limit" : "Done");
    } else if (browser_fetch(target) < 0) return;
    br_copy(g_url, target, BR_URL); br_copy(g_address, target, BR_URL);
    g_scroll = 0; g_focus = 0; g_replace = 0;
    if (record) {
        if (g_hist_pos >= 0 && br_same(target, &g_history[g_hist_pos * BR_URL])) return;
        g_hist_count = g_hist_pos + 1;
        if (g_hist_count == BR_HISTORY) {
            for (n = 1; n < BR_HISTORY; n++)
                br_copy(&g_history[(n - 1) * BR_URL], &g_history[n * BR_URL], BR_URL);
            g_hist_count--;
        }
        g_hist_pos = g_hist_count++;
        br_copy(&g_history[g_hist_pos * BR_URL], target, BR_URL);
    }
}

/* One layout pass handles drawing, link hit testing, and resize reflow alike. */
static int browser_layout(int paint, int hit_x, int hit_y) {
    int i, x = 0, row = 0, hit = 0, bg = rgb(247, 249, 252);
    g_focus_row = -1;
    for (i = 0; i < br_length; i++) {
        int c = br_text[i], mark = br_marks[i], word = 0, j;
        if (c == '\n') { row++; x = 0; continue; }
        if (c != ' ' && (i == 0 || br_text[i - 1] == ' ' || br_text[i - 1] == '\n')) {
            j = i;
            while (j < br_length && br_text[j] != ' ' && br_text[j] != '\n' && word <= g_cols) { word++; j++; }
            if (word <= g_cols && x + word > g_cols) { row++; x = 0; }
        }
        if (x >= g_cols) { row++; x = 0; }
        if (mark && mark == g_focus && g_focus_row < 0) g_focus_row = row;
        if (row >= g_scroll && row < g_scroll + g_visible) {
            int y = 38 + (row - g_scroll) * 13;
            if (paint) {
                int col = mark ? rgb(32, 92, 188) : rgb(30, 40, 56);
                int cbg = mark && g_focus == mark ? rgb(212, 230, 255) : bg;
                wm_char(10 + x * 8, y, c, col, cbg);
                if (mark) wm_rect(10 + x * 8, y + 9, 8, 1, col);
            }
            if (hit_x >= 10 + x * 8 && hit_x < 18 + x * 8 && hit_y >= y && hit_y < y + 13) hit = mark;
        }
        x++;
    }
    g_rows = row + 1;
    return hit;
}

static void browser_draw(void) {
    int w, h, n, start;
    wm_begin_draw(g_wid);
    if (wm_skip_draw()) { wm_end_draw(g_wid); return; }
    w = wm_width(); h = wm_height();
    g_cols = sdiv(w - 30, 8); if (g_cols < 1) g_cols = 1;
    g_visible = sdiv(h - 62, 13); if (g_visible < 1) g_visible = 1;
    browser_layout(0, -1, -1);
    if (g_scroll > g_rows - g_visible) g_scroll = g_rows - g_visible;
    if (g_scroll < 0) g_scroll = 0;
    wm_clear(rgb(247, 249, 252));
    wm_rect(0, 0, w, 28, rgb(28, 43, 65));
    wm_text(6, 10, "<  >  R  H", rgb(220, 234, 255), rgb(28, 43, 65));
    wm_rect(94, 4, w - 98, 20, g_focus == -1 ? rgb(210, 229, 255) : rgb(236, 241, 248));
    n = sdiv(w - 114, 8); if (n < 1) n = 1;
    start = br_len(g_address) - n + (g_focus == -1 ? 1 : 0); if (start < 0) start = 0;
    if (n > br_len(g_address) - start) n = br_len(g_address) - start;
    wm_text_n(100, 10, g_address + start, n, rgb(25, 40, 65),
              g_focus == -1 ? rgb(210, 229, 255) : rgb(236, 241, 248));
    if (g_focus == -1) wm_char(100 + (br_len(g_address) - start) * 8, 10, '_', rgb(25, 40, 65), rgb(210, 229, 255));
    browser_layout(1, -1, -1);
    wm_rect(w - 12, 30, 10, h - 52, rgb(225, 231, 239));
    if (g_rows > g_visible) {
        int track = h - 56;
        int thumb = sdiv(track * g_visible, g_rows); if (thumb < 10) thumb = 10;
        int top = sdiv(g_scroll * (track - thumb), g_rows - g_visible);
        wm_rect(w - 11, 32 + top, 8, thumb, rgb(90, 130, 180));
    }
    wm_rect(0, h - 20, w, 20, rgb(226, 233, 242));
    wm_text(6, h - 13, g_status, rgb(45, 65, 90), rgb(226, 233, 242));
    wm_end_draw(g_wid);
}

static void browser_follow(int link) {
    if (link > 0 && link <= br_nlinks) browser_open(&br_links[(link - 1) * BR_URL], 1);
}
static void browser_history(int delta) {
    int pos = g_hist_pos + delta;
    if (pos < 0 || pos >= g_hist_count) return;
    browser_open(&g_history[pos * BR_URL], 0);
    if (br_same(g_url, &g_history[pos * BR_URL])) g_hist_pos = pos;
}

int main(void) {
    int demo = 0, i;
    const char *initial = "about:home";
    for (i = 1; i < sys_argc(); i++) {
        const char *arg = (const char *)sys_argv(i);
        if (br_eq(arg, "-d")) demo = 1;
        else initial = arg;
    }
    g_wid = wm_create("Maynix Web", 560, 390);
    if (g_wid < 0) return 1;
    browser_open(initial, 1);
    browser_draw();
    if (demo) {
        puts("browser: "); puts(g_status); puts(" chars="); putint(br_length);
        puts(" links="); putint(br_nlinks); puts("\n");
        if (g_hist_count) { puts("browser: page text:\n"); puts(br_text); puts("\n"); }
        wm_destroy(g_wid);
        return g_hist_count ? 0 : 1;
    }
    while (1) {
        int ev = wm_wait_event(g_wid), et = ev_type(ev);
        if (et == WM_EV_CLOSE) break;
        if (et == WM_EV_KEY) {
            int k = ev_key(ev), n = br_len(g_address);
            if (k == 12) { g_focus = -1; g_replace = 1; }
            else if (g_focus == -1) {
                if (k == KEY_ESC) { g_focus = 0; br_copy(g_address, g_url, BR_URL); }
                else if (k == 10 || k == 13) browser_open(g_address, 1);
                else if (k == 8 || k == 127) {
                    if (g_replace) g_address[0] = 0;
                    else if (n) g_address[n - 1] = 0;
                    g_replace = 0;
                } else if (k >= 32 && k <= 126) {
                    if (g_replace) { n = 0; g_replace = 0; }
                    if (n < BR_URL - 1) { g_address[n++] = k; g_address[n] = 0; }
                }
            } else if (k == KEY_UP) g_scroll--;
            else if (k == KEY_DOWN) g_scroll++;
            else if (k == KEY_PGUP) g_scroll -= g_visible;
            else if (k == KEY_PGDN || k == ' ') g_scroll += g_visible;
            else if (k == KEY_HOME) g_scroll = 0;
            else if (k == KEY_END) g_scroll = g_rows;
            else if (k == 9) {
                g_focus++; if (g_focus > br_nlinks) g_focus = 0;
                /* Reveal the selected link by finding its layout row. */
                if (g_focus) {
                    browser_layout(0, -1, -1);
                    if (g_focus_row >= 0 && (g_focus_row < g_scroll || g_focus_row >= g_scroll + g_visible))
                        g_scroll = g_focus_row;
                }
            } else if (k == 10 || k == 13) browser_follow(g_focus);
        } else if (et == WM_EV_MOUSE_DOWN) {
            int x = ev_mx(ev), y = ev_my(ev);
            if (y < 28) {
                if (x >= 94) { g_focus = -1; g_replace = 1; }
                else if (x < 24) browser_history(-1);
                else if (x < 48) browser_history(1);
                else if (x < 72) browser_open(g_url, 0);
                else browser_open("about:home", 1);
            } else if (x >= g_cols * 8 + 18) {
                if (y < wm_height() / 2) g_scroll -= g_visible;
                else g_scroll += g_visible;
            } else { g_focus = 0; browser_follow(browser_layout(0, x, y)); }
        } else if (et != WM_EV_REDRAW) continue;
        browser_draw();
    }
    wm_destroy(g_wid);
    return 0;
}
