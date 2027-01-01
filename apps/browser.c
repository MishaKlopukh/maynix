/* Small standalone HTTP/HTTPS/HTML browser with TLS 1.3 (RFC 8446). */
#include "../include/libc/wm.h"
#include "../libc/tls.c"
#include "browser_page.h"

#define BR_HISTORY 8
static tls_conn_t g_tls;
static int g_loader;
static int g_load_record;
static int g_load_history = -1;
static int g_fetch_html;
static char g_load_url[BR_URL];
static char g_load_path[64];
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
    if (syscall(SYS_NET, NET_OP_DNS, (int)host, (int)&ip) < 0) {
        browser_status("Cannot resolve host"); return -1;
    }
    fd = syscall(SYS_NET, NET_OP_SOCKET, SOCK_STREAM, 0);
    if (fd < 0) { browser_status("Cannot open socket"); return -1; }
    rq.fd = fd; rq.ip = ip; rq.port = port; rq.buf = 0; rq.len = 0; rq.flags = 0;
    if (syscall(SYS_NET, NET_OP_CONNECT, (int)&rq, 0) < 0) {
        close(fd); browser_status("Connection failed"); return -1;
    }
    if (use_tls) {
        browser_status("TLS 1.3 handshake...");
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
    g_fetch_html = h;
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

/* Workers never draw or touch the GUI process's document state. */
static int browser_worker(const char *url, const char *path) {
    char target[BR_URL];
    int ok = -1, fd, n, pos = 0;
    if (br_url("", url, target) < 0 ||
        (!br_prefix(target, "http://") && !br_prefix(target, "https://")))
        browser_status("Invalid network URL");
    else ok = browser_fetch(target);
    g_response[0] = ok < 0 ? 'E' : (g_fetch_html ? 'H' : 'T');
    br_copy(g_response + 1, g_status, 96);
    g_response[96] = 0;
    br_copy(g_response + 97, ok < 0 ? "" : br_source, BR_DOC);
    n = 98 + br_len(g_response + 97);
    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC);
    if (fd < 0) return 1;
    while (pos < n) {
        int w = write(fd, g_response + pos, n - pos);
        if (w <= 0) { close(fd); return 1; }
        pos += w;
    }
    close(fd);
    return 0;
}

static void browser_cancel(void) {
    if (g_loader > 0) {
        kill(g_loader, 9);
        waitpid(g_loader, 0, 0);
        g_loader = 0;
    }
    g_load_history = -1;
    unlink(g_load_path);
}

static void browser_commit(const char *target, int record) {
    int n;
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

/* Poll completion so input, redraws and window close remain responsive. */
static int browser_loaded(void) {
    int st = 0, fd, n, total = 0;
    if (g_loader <= 0 || waitpid(g_loader, &st, WNOHANG) == 0) return 0;
    g_loader = 0;
    fd = open(g_load_path, O_RDONLY);
    if (fd >= 0) {
        while (total < BR_DOC + 98) {
            n = read(fd, g_response + total, BR_DOC + 98 - total);
            if (n <= 0) break;
            total += n;
        }
        close(fd);
    }
    unlink(g_load_path);
    if (st || total < 98 || g_response[total - 1] != 0 || g_response[96] != 0) {
        browser_status("Page loader failed");
    } else if (g_response[0] == 'H' || g_response[0] == 'T') {
        br_copy(br_source, g_response + 97, BR_DOC);
        br_parse(g_load_url, g_response[0] == 'H');
        browser_commit(g_load_url, g_load_record);
        if (g_load_history >= 0) g_hist_pos = g_load_history;
        browser_status(g_response + 1);
    } else browser_status(g_response + 1);
    g_load_history = -1;
    return 1;
}

static void browser_open(const char *ref, int record) {
    char target[BR_URL];
    int fd, n, total;
    if (br_url("", ref, target) < 0) {
        browser_status("Use http://, https://, file:///path, or about:home");
        return;
    }
    browser_cancel();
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
    } else {
        char *av[5];
        br_copy(g_load_url, target, BR_URL);
        g_load_record = record;
        av[0] = "/bin/browser"; av[1] = "--fetch";
        av[2] = g_load_url; av[3] = g_load_path; av[4] = 0;
        g_loader = spawn(av[0], av, SPAWN_PREEMPT | SPAWN_NOWAIT | SPAWN_CORE0);
        if (g_loader < 0) { g_loader = 0; browser_status("Cannot start page loader"); }
        return;
    }
    browser_commit(target, record);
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
    if (g_loader > 0) g_load_history = pos;
    else if (br_same(g_url, &g_history[pos * BR_URL])) g_hist_pos = pos;
}

int main(void) {
    int demo = 0, cancel_test = 0, i;
    const char *initial = "about:home";
    if (u_argc() == 4 && br_eq((const char *)u_argv(1), "--fetch"))
        return browser_worker((const char *)u_argv(2), (const char *)u_argv(3));
    br_copy(g_load_path, "/tmp/browser-", 64);
    {
        int pid = getpid(), n = 13, j;
        /* Fixed-width decimal PID keeps concurrent browsers' files separate. */
        for (j = 9; j >= 0; j--) { g_load_path[n + j] = '0' + pid % 10; pid /= 10; }
        g_load_path[n + 10] = 0;
    }
    for (i = 1; i < u_argc(); i++) {
        const char *arg = (const char *)u_argv(i);
        if (br_eq(arg, "-d")) demo = 1;
        else if (br_eq(arg, "--test-loader")) { demo = 1; cancel_test = 1; }
        else initial = arg;
    }
    g_wid = wm_create("Maynix Web", 560, 390);
    if (g_wid < 0) return 1;
    if (cancel_test) {
        int child, st;
        browser_open("http://10.0.2.3/", 1);
        child = g_loader;
        browser_open("about:home", 1);
        if (child <= 0 || g_loader || g_hist_count != 1 || waitpid(child, &st, WNOHANG) >= 0) {
            puts("browser: loader cancellation FAIL\n");
            browser_cancel(); wm_destroy(g_wid); return 1;
        }
        puts("browser: loader cancellation PASS\n");
    } else browser_open(initial, 1);
    browser_draw();
    if (demo) {
        while (g_loader > 0) { browser_loaded(); usleep(4000); }
        puts("browser: "); puts(g_status); puts(" chars="); u_putint(br_length);
        puts(" links="); u_putint(br_nlinks); puts("\n");
        if (g_hist_count) { puts("browser: page text:\n"); puts(br_text); puts("\n"); }
        wm_destroy(g_wid);
        return g_hist_count ? 0 : 1;
    }
    while (1) {
        int completed = browser_loaded();
        int ev = g_loader > 0 ? wm_poll_event(g_wid) : (completed ? WM_EV_REDRAW : wm_wait_event(g_wid));
        int et = ev_type(ev);
        if (completed) browser_draw();
        if (et == WM_EV_NONE) { usleep(4000); continue; }
        if (et == WM_EV_CLOSE) break;
        if (et == WM_EV_KEY) {
            int k = ev_key(ev), n = br_len(g_address);
            if (k == KEY_ESC && g_loader > 0) { browser_cancel(); browser_status("Cancelled"); }
            else if (k == 12) { g_focus = -1; g_replace = 1; }
            else if (g_focus == -1) {
                if (k == KEY_ESC) { browser_cancel(); browser_status("Cancelled"); g_focus = 0; br_copy(g_address, g_url, BR_URL); }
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
    browser_cancel();
    wm_destroy(g_wid);
    return 0;
}
