/* Shared transport, document state, and navigation for the two frontends. */
#ifndef MAYNIX_SMALLWEB_CORE_H
#define MAYNIX_SMALLWEB_CORE_H
#include "../include/libc/unistd.h"
#include "../include/libc/stdio.h"
#include "../include/libc/net.h"
#include "../libc/tls.c"
#include "smallweb_protocol.h"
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
static int g_focus;
static int g_replace;

static void browser_draw(void);
static void browser_status(const char *s) { br_copy(g_status, s, 96); }

static int browser_fetch(const char *url) {
    char host[BR_URL], req[BR_URL + 4];
    int gem = br_prefix(url, "gemini://"), i = 9, h = 0, port = 0;
    int fd, ip = 0, n, p, total = 0, type = '1', mode = 3;
    while (url[i] && url[i] != ':' && url[i] != '/' && url[i] != '?') {
        int c = url[i++];
        if (c <= 32 || c > 126 || c == '@' || c == '[' || c == ']') { browser_status("Invalid hostname"); return -1; }
        host[h++] = c;
    }
    host[h] = 0;
    if (!h) { browser_status("Missing hostname"); return -1; }
    if (url[i] == ':') {
        i++;
        while (url[i] >= '0' && url[i] <= '9') {
            port = port * 10 + url[i++] - '0';
            if (port > 65535) break;
        }
        if (!port || port > 65535 || (url[i] && url[i] != '/' && url[i] != '?')) { browser_status("Invalid port"); return -1; }
    } else port = gem ? 1965 : 70;
    n = 0;
    if (gem) {
        for (p = 0; url[p]; p++) {
            if (url[p] <= 32 || url[p] > 126) { browser_status("URL requires escaped ASCII"); return -1; }
        }
        br_copy(req, url, BR_URL); n = br_len(req);
    } else {
        if (url[i] == '/') { i++; if (url[i]) type = url[i++]; }
        if (type != '0' && type != '1' && type != '7') { browser_status("Supported Gopher types: 0, 1, 7"); return -1; }
        mode = type == '0' ? 2 : 1;
        while (url[i]) {
            int c = url[i++];
            if (c == '?' && type == '7') c = '\t';
            else if (c == '%') {
                int hi = sw_hex(url[i]), lo;
                if (!url[i] || !url[i + 1]) { browser_status("Invalid percent escape"); return -1; }
                lo = sw_hex(url[i + 1]);
                if (hi < 0 || lo < 0) { browser_status("Invalid percent escape"); return -1; }
                c = hi * 16 + lo; i += 2;
            }
            if (!c || c == '\r' || c == '\n' || (c < 32 && c != '\t') || c == 127) {
                browser_status("Invalid selector"); return -1;
            }
            req[n++] = c;
        }
    }
    req[n++] = '\r'; req[n++] = '\n'; req[n] = 0;
    if (net_resolve(host, &ip) < 0) { browser_status("Cannot resolve host"); return -1; }
    fd = m_socket(SOCK_STREAM);
    if (fd < 0) { browser_status("Cannot open socket"); return -1; }
    if (m_connect(fd, ip, port) < 0) { close(fd); browser_status("Connection failed"); return -1; }
    if (gem && tls_connect(&g_tls, fd, host) != TLS_OK) { close(fd); browser_status("TLS handshake failed"); return -1; }
    i = 0;
    while (i < n) {
        p = gem ? tls_write(&g_tls, (const unsigned char *)(req + i), n - i) : write(fd, req + i, n - i);
        if (p <= 0) { if (gem) tls_close(&g_tls); close(fd); browser_status("Request failed"); return -1; }
        i += p;
    }
    while (total < BR_DOC + 1023) {
        n = gem ? tls_read(&g_tls, (unsigned char *)(g_response + total), BR_DOC + 1023 - total)
                : read(fd, g_response + total, BR_DOC + 1023 - total);
        if (n <= 0) break;
        total += n;
        /* Non-success Gemini responses have no body; don't wait for EOF. */
        if (gem && total >= 2 && g_response[0] != '2') {
            for (p = 0; p + 1 < total; p++) if (g_response[p] == '\r' && g_response[p + 1] == '\n') break;
            if (p + 1 < total) break;
        }
    }
    if (gem) tls_close(&g_tls);
    close(fd); g_response[total] = 0;
    if (gem && total == 0) {
        if (n == TLS_ERR_ALERT) browser_status("Server sent a TLS alert before Gemini response");
        else if (n == TLS_ERR_OVERFLOW) browser_status("TLS response record exceeds supported size");
        else if (n < 0) browser_status("TLS read failed before Gemini response");
        else browser_status("Server closed before Gemini response");
        return -1;
    }
    p = 0;
    browser_status("Done");
    if (gem) {
        while (p + 1 < total && !(g_response[p] == '\r' && g_response[p + 1] == '\n')) p++;
        if (p + 1 >= total || p < 3 || p > 1027 || g_response[0] < '1' || g_response[0] > '6' ||
            g_response[1] < '0' || g_response[1] > '9' || g_response[2] != ' ') { browser_status("Invalid Gemini header"); return -1; }
        g_response[p] = 0;
        if (g_response[0] != '2') {
            br_copy(br_source, g_response, BR_DOC); sw_parse(url, 0);
            if (g_response[0] == '3') {
                int mark = sw_link(url, g_response + 3), k;
                for (k = 3; k < br_length; k++) br_marks[k] = mark;
                browser_status("Redirect: follow link to continue");
            } else if (g_response[0] == '1') {
                browser_status(g_response[1] == '1' ? "Sensitive input is not supported" :
                               "Input required: append ?escaped-query to URL");
            }
            else browser_status("Gemini server error or client certificate required");
            return 0;
        }
        if (!br_prefix(g_response + 3, "text/")) { browser_status("Only Gemini text content is supported"); return -1; }
        mode = br_prefix(g_response + 3, "text/gemini") &&
               (!g_response[14] || g_response[14] == ';' || br_space(g_response[14])) ? 3 : 0;
        p += 2;
    }
    br_copy(br_source, g_response + p, BR_DOC); sw_parse(url, mode);
    if (total == BR_DOC + 1023 || br_len(g_response + p) >= BR_DOC - 1 || br_clipped) browser_status("Page truncated at browser size limit");
    return 0;
}

static void browser_home(void) {
    br_copy(br_source, "# Maynix Small Web\nGopher and Gemini\n=> gopher://gopher.floodgap.com/1 Gopher directory\n=> gemini://geminiprotocol.net/ Gemini protocol\n", BR_DOC);
    sw_parse("about:home", 3);
    browser_status("Ready");
}

static void browser_open(const char *ref, int record) {
    char target[BR_URL];
    int fd, n, total;
    if (br_url("", ref, target) < 0 || (!br_prefix(target, "gopher://") && !br_prefix(target, "gemini://") && !br_prefix(target, "file://") && !br_eq(target, "about:home"))) {
        browser_status("Use gopher://, gemini://, file:///path, or about:home");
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
        sw_parse(target, (n >= 4 && br_eq(target + n - 4, ".gmi")) ? 3 : 0);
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

static void browser_follow(int link) {
    if (link > 0 && link <= br_nlinks) browser_open(&br_links[(link - 1) * BR_URL], 1);
}
static void browser_history(int delta) {
    int pos = g_hist_pos + delta;
    if (pos < 0 || pos >= g_hist_count) return;
    browser_open(&g_history[pos * BR_URL], 0);
    if (br_same(g_url, &g_history[pos * BR_URL])) g_hist_pos = pos;
}

#endif

