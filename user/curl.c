/* ============================================================================
 * curl — MAYNIX command-line HTTP/1.1, HTTPS (TLS 1.3), and file:// client
 *   Standalone MEX2 executable installed at /bin/curl.
 * ============================================================================ */

#include "../include/libc/stdio.h"
#include "../include/libc/stdlib.h"
#include "../include/libc/unistd.h"
#include "../include/libc/string.h"
#include "../include/libc/fcntl.h"
#include "../include/libc/net.h"
#include "../libc/tls.c"
#include "curl_http.h"

#define CURL_MAX_HEADERS 16
#define CURL_HDR_BUF_CAP 4096
#define CURL_IO_BUF_CAP  2048
#define CURL_REQ_BUF_CAP 4096
#define CURL_BODY_CAP    4096

static tls_conn_t g_tls;
static char g_hdr_buf[CURL_HDR_BUF_CAP];
static char g_io_buf[CURL_IO_BUF_CAP];
static char g_dec_buf[CURL_IO_BUF_CAP];
static char g_req_buf[CURL_REQ_BUF_CAP];
static char g_body_buf[CURL_BODY_CAP];
static char g_eff_url[CURL_LOC_CAP + 16];
static char g_ctype[CURL_CTYPE_CAP];

static void err_str(const char *s) {
    int n = strlen(s);
    if (n > 0) write(STDERR_FILENO, s, n);
}

static void err_line_pref(const char *pref, const char *data, int len) {
    int i = 0;
    while (i < len) {
        int start = i;
        while (i < len && data[i] != '\n') i++;
        int end = i;
        if (end > start && data[end - 1] == '\r') end--;
        if (end > start) {
            err_str(pref);
            write(STDERR_FILENO, data + start, end - start);
            err_str("\n");
        }
        if (i < len) i++;
    }
}

static void print_usage(void) {
    u_puts(
        "Usage: curl [options] <url>\n"
        "Options:\n"
        "  -A, --user-agent <str>  Send User-Agent header\n"
        "  -d, --data <data>       HTTP POST body (use @file or @- with -d)\n"
        "      --data-raw <data>   HTTP POST body (literal, no @file expansion)\n"
        "  -f, --fail              Fail silently on HTTP errors >= 400 (exit 22)\n"
        "  -H, --header <header>   Add custom request header (up to 16)\n"
        "  -h, --help              Show this help text\n"
        "  -i, --include           Include response headers in output\n"
        "  -I, --head              Send HEAD request and show headers only\n"
        "  -k, --insecure          Allow TLS connections without CA verification\n"
        "  -L, --location          Follow HTTP 3xx redirects\n"
        "      --max-redirs <N>    Maximum redirects to follow (default 5)\n"
        "  -o, --output <file>     Write output to <file> ('-' for stdout)\n"
        "  -O, --remote-name       Write output to local file named like URL leaf\n"
        "  -s, --silent            Silent mode (suppress errors unless -S)\n"
        "  -S, --show-error        Show errors even with -s\n"
        "  -V, --version           Show version information\n"
        "  -v, --verbose           Verbose protocol trace to stderr\n"
        "  -w, --write-out <fmt>   Write summary format string after transfer\n"
        "  -X, --request <method>  Specify HTTP request method\n"
        "  -0, --http1.0           Use HTTP/1.0 instead of HTTP/1.1\n"
        "Protocols: http://, https:// (TLS 1.3), file://\n"
    );
}

static void print_version(void) {
    u_puts("curl 1.0 (MAYNIX; HTTP/1.1 TLS/1.3 ChaCha20-Poly1305 X25519)\n");
}

static int parse_nonneg_int(const char *s, int *out) {
    int v = 0, i = 0;
    if (!s || !s[0]) return -1;
    while (s[i]) {
        if (s[i] < '0' || s[i] > '9') return -1;
        v = v * 10 + (s[i] - '0');
        i++;
    }
    *out = v;
    return 0;
}

static int str_eq_ci(const char *a, const char *b) {
    int i = 0;
    while (a[i] && b[i]) {
        if (ch_lower(a[i] & 0xFF) != ch_lower(b[i] & 0xFF)) return 0;
        i++;
    }
    return a[i] == b[i];
}

static int hdr_list_has(char **hdrs, int nhdrs, const char *name_colon) {
    int i;
    for (i = 0; i < nhdrs; i++) {
        if (ch_prefix_ci(hdrs[i], name_colon)) return 1;
    }
    return 0;
}

static int write_all_fd(int fd, const char *buf, int len) {
    int pos = 0;
    while (pos < len) {
        int n = write(fd, buf + pos, len - pos);
        if (n <= 0) return -1;
        pos += n;
    }
    return pos;
}

static int transport_write_all(int fd, int use_tls, const char *buf, int len) {
    int pos = 0;
    while (pos < len) {
        int n = use_tls ? tls_write(&g_tls, (const unsigned char *)(buf + pos), len - pos)
                        : write(fd, buf + pos, len - pos);
        if (n <= 0) return -1;
        pos += n;
    }
    return pos;
}

static int transport_read(int fd, int use_tls, char *buf, int cap) {
    if (use_tls) return tls_read(&g_tls, (unsigned char *)buf, cap);
    return read(fd, buf, cap);
}

static void emit_write_out(const char *fmt, int http_code, int size_dl,
                           const char *eff_url, int nredirs, const char *ctype) {
    int i = 0;
    while (fmt[i]) {
        if (fmt[i] == '\\' && fmt[i + 1]) {
            char c = fmt[++i];
            if (c == 'n') c = '\n';
            else if (c == 'r') c = '\r';
            else if (c == 't') c = '\t';
            write(STDOUT_FILENO, &c, 1);
            i++;
        } else if (fmt[i] == '%' && fmt[i + 1] == '%') {
            write(STDOUT_FILENO, "%", 1);
            i += 2;
        } else if (fmt[i] == '%' && fmt[i + 1] == '{') {
            int s = i + 2;
            int e = s;
            while (fmt[e] && fmt[e] != '}') e++;
            if (fmt[e] == '}') {
                char key[32];
                int kl = e - s;
                if (kl > 31) kl = 31;
                memcpy(key, fmt + s, kl);
                key[kl] = 0;
                char num[24];
                if (strcmp(key, "http_code") == 0) {
                    itoa(http_code, num, 10);
                    write(STDOUT_FILENO, num, strlen(num));
                } else if (strcmp(key, "size_download") == 0) {
                    itoa(size_dl, num, 10);
                    write(STDOUT_FILENO, num, strlen(num));
                } else if (strcmp(key, "num_redirects") == 0) {
                    itoa(nredirs, num, 10);
                    write(STDOUT_FILENO, num, strlen(num));
                } else if (strcmp(key, "url_effective") == 0) {
                    write(STDOUT_FILENO, eff_url, strlen(eff_url));
                } else if (strcmp(key, "content_type") == 0) {
                    write(STDOUT_FILENO, ctype, strlen(ctype));
                }
                i = e + 1;
            } else {
                write(STDOUT_FILENO, &fmt[i++], 1);
            }
        } else {
            write(STDOUT_FILENO, &fmt[i++], 1);
        }
    }
}

static int open_output(const char *out_path, int remote_name, const char *url_path,
                       int *need_close, int show_err) {
    char name_buf[CURL_PATH_CAP];
    const char *target = out_path;
    if (!target && remote_name) {
        curl_remote_name(url_path, name_buf, CURL_PATH_CAP);
        target = name_buf;
    }
    if (!target || strcmp(target, "-") == 0) {
        *need_close = 0;
        return STDOUT_FILENO;
    }
    int fd = open(target, O_WRONLY | O_CREAT | O_TRUNC);
    if (fd < 0) {
        if (show_err) {
            err_str("curl: cannot open output file: ");
            err_str(target);
            err_str("\n");
        }
        return -1;
    }
    *need_close = 1;
    return fd;
}

static int req_append(int pos, const char *s) {
    int i = 0;
    while (s[i] && pos < CURL_REQ_BUF_CAP - 1) g_req_buf[pos++] = s[i++];
    g_req_buf[pos] = 0;
    return pos;
}

static int read_data_source(const char *spec, int expand_at, int *out_len, int show_err) {
    if (!expand_at || spec[0] != '@') {
        int n = strlen(spec);
        if (n > CURL_BODY_CAP) n = CURL_BODY_CAP;
        if (n > 0) memcpy(g_body_buf, spec, n);
        *out_len = n;
        return 0;
    }
    const char *path = spec + 1;
    int fd;
    int close_fd = 0;
    if (strcmp(path, "-") == 0) {
        fd = STDIN_FILENO;
    } else {
        fd = open(path, O_RDONLY);
        if (fd < 0) {
            if (show_err) {
                err_str("curl: cannot read data file: ");
                err_str(path);
                err_str("\n");
            }
            return -1;
        }
        close_fd = 1;
    }
    int total = 0;
    while (total < CURL_BODY_CAP) {
        int r = read(fd, g_body_buf + total, CURL_BODY_CAP - total);
        if (r <= 0) break;
        total += r;
    }
    if (close_fd) close(fd);
    *out_len = total;
    return 0;
}

static int stream_body_out(int out_fd, const char *data, int len,
                           int is_chunked, curl_chunk_dec_t *cd,
                           int *dl_bytes, int show_err) {
    if (len <= 0) return 0;
    if (!is_chunked) {
        if (write_all_fd(out_fd, data, len) < 0) {
            if (show_err) err_str("curl: write error\n");
            return -1;
        }
        *dl_bytes += len;
        return 0;
    }
    int dec_n = curl_chunk_decode(cd, data, len, g_dec_buf, CURL_IO_BUF_CAP);
    if (dec_n < 0) {
        if (show_err) err_str("curl: malformed chunked encoding\n");
        return -1;
    }
    if (dec_n > 0) {
        if (write_all_fd(out_fd, g_dec_buf, dec_n) < 0) {
            if (show_err) err_str("curl: write error\n");
            return -1;
        }
        *dl_bytes += dec_n;
    }
    return 0;
}

int main(void) {
    int ac = u_argc();
    int opt_include = 0;
    int opt_head = 0;
    int opt_follow = 0;
    int opt_max_redirs = 5;
    int opt_fail = 0;
    int opt_silent = 0;
    int opt_show_err = 0;
    int opt_verbose = 0;
    int opt_http10 = 0;
    int opt_remote_name = 0;
    int has_method = 0;
    int has_data = 0;
    int data_len = 0;
    const char *method = "GET";
    const char *user_agent = "curl/1.0 (MAYNIX)";
    const char *out_path = (const char *)0;
    const char *write_out = (const char *)0;
    const char *url_arg = (const char *)0;
    char *custom_hdrs[CURL_MAX_HEADERS];
    int n_hdrs = 0;
    int end_opts = 0;
    int i;

    for (i = 1; i < ac; i++) {
        const char *a = u_argv(i);
        if (!end_opts && strcmp(a, "--") == 0) {
            end_opts = 1;
            continue;
        }
        if (!end_opts && a[0] == '-' && a[1] != 0) {
            if (strcmp(a, "-h") == 0 || strcmp(a, "--help") == 0) {
                print_usage();
                return 0;
            }
            if (strcmp(a, "-V") == 0 || strcmp(a, "--version") == 0) {
                print_version();
                return 0;
            }
            if (strcmp(a, "--include") == 0) { opt_include = 1; continue; }
            if (strcmp(a, "--head") == 0) { opt_head = 1; continue; }
            if (strcmp(a, "--location") == 0) { opt_follow = 1; continue; }
            if (strcmp(a, "--fail") == 0) { opt_fail = 1; continue; }
            if (strcmp(a, "--silent") == 0) { opt_silent = 1; continue; }
            if (strcmp(a, "--show-error") == 0) { opt_show_err = 1; continue; }
            if (strcmp(a, "--verbose") == 0) { opt_verbose = 1; continue; }
            if (strcmp(a, "--insecure") == 0) { continue; }
            if (strcmp(a, "--http1.0") == 0) { opt_http10 = 1; continue; }
            if (strcmp(a, "--remote-name") == 0) { opt_remote_name = 1; continue; }
            if ((strcmp(a, "-X") == 0 || strcmp(a, "--request") == 0) && i + 1 < ac) {
                method = u_argv(++i);
                has_method = 1;
                continue;
            }
            if ((strcmp(a, "-H") == 0 || strcmp(a, "--header") == 0) && i + 1 < ac) {
                if (n_hdrs < CURL_MAX_HEADERS) custom_hdrs[n_hdrs++] = u_argv(++i);
                else i++;
                continue;
            }
            if ((strcmp(a, "-d") == 0 || strcmp(a, "--data") == 0) && i + 1 < ac) {
                if (read_data_source(u_argv(++i), 1, &data_len, 1) < 0) return 26;
                has_data = 1;
                continue;
            }
            if (strcmp(a, "--data-raw") == 0 && i + 1 < ac) {
                if (read_data_source(u_argv(++i), 0, &data_len, 1) < 0) return 26;
                has_data = 1;
                continue;
            }
            if ((strcmp(a, "-A") == 0 || strcmp(a, "--user-agent") == 0) && i + 1 < ac) {
                user_agent = u_argv(++i);
                continue;
            }
            if ((strcmp(a, "-o") == 0 || strcmp(a, "--output") == 0) && i + 1 < ac) {
                out_path = u_argv(++i);
                continue;
            }
            if ((strcmp(a, "-w") == 0 || strcmp(a, "--write-out") == 0) && i + 1 < ac) {
                write_out = u_argv(++i);
                continue;
            }
            if (strcmp(a, "--max-redirs") == 0 && i + 1 < ac) {
                if (parse_nonneg_int(u_argv(++i), &opt_max_redirs) < 0) {
                    err_str("curl: invalid --max-redirs value\n");
                    return 2;
                }
                continue;
            }
            /* Handle short flags and combined boolean clusters like -fsSL */
            if (a[1] != '-') {
                int j = 1;
                while (a[j]) {
                    char f = a[j];
                    if (f == 'i') opt_include = 1;
                    else if (f == 'I') opt_head = 1;
                    else if (f == 'L') opt_follow = 1;
                    else if (f == 'f') opt_fail = 1;
                    else if (f == 's') opt_silent = 1;
                    else if (f == 'S') opt_show_err = 1;
                    else if (f == 'v') opt_verbose = 1;
                    else if (f == 'k') { /* no-op */ }
                    else if (f == '0') opt_http10 = 1;
                    else if (f == 'O') opt_remote_name = 1;
                    else if (f == 'X' || f == 'H' || f == 'd' || f == 'A' || f == 'o' || f == 'w') {
                        const char *val = (a[j + 1] != 0) ? (a + j + 1)
                                        : (i + 1 < ac) ? u_argv(++i)
                                        : (const char *)0;
                        if (!val) {
                            err_str("curl: option requires an argument\n");
                            return 2;
                        }
                        if (f == 'X') { method = val; has_method = 1; }
                        else if (f == 'H') { if (n_hdrs < CURL_MAX_HEADERS) custom_hdrs[n_hdrs++] = (char *)val; }
                        else if (f == 'd') {
                            if (read_data_source(val, 1, &data_len, 1) < 0) return 26;
                            has_data = 1;
                        }
                        else if (f == 'A') user_agent = val;
                        else if (f == 'o') out_path = val;
                        else if (f == 'w') write_out = val;
                        break;
                    } else {
                        dprintf(STDERR_FILENO, "curl: unknown option '-%c'\n", f);
                        return 2;
                    }
                    j++;
                }
                continue;
            }
            dprintf(STDERR_FILENO, "curl: unknown option '%s'\n", a);
            return 2;
        }
        url_arg = a;
    }

    int show_err = (!opt_silent || opt_show_err);
    if (!url_arg) {
        if (show_err) err_str("curl: try 'curl --help' for more information\n");
        return 2;
    }

    if (!has_method) {
        if (opt_head) method = "HEAD";
        else if (has_data) method = "POST";
        else method = "GET";
    }

    curl_url_t cur_url;
    if (curl_parse_url(url_arg, &cur_url) < 0) {
        if (show_err) {
            err_str("curl: invalid or unsupported URL: ");
            err_str(url_arg);
            err_str("\n");
        }
        return 3;
    }

    int out_fd = -1;
    int out_need_close = 0;
    int n_redirs = 0;
    int final_code = 0;
    int total_dl = 0;
    g_ctype[0] = 0;

    for (;;) {
        curl_format_url(&cur_url, g_eff_url, sizeof(g_eff_url));

        /* Handle file:// locally */
        if (cur_url.scheme == CURL_SCHEME_FILE) {
            int ffd = open(cur_url.path, O_RDONLY);
            if (ffd < 0) {
                if (show_err) {
                    err_str("curl: (37) couldn't open file: ");
                    err_str(cur_url.path);
                    err_str("\n");
                }
                if (out_need_close && out_fd >= 0) close(out_fd);
                return 37;
            }
            if (out_fd < 0) {
                out_fd = open_output(out_path, opt_remote_name, cur_url.path, &out_need_close, show_err);
                if (out_fd < 0) { close(ffd); return 23; }
            }
            int r;
            while ((r = read(ffd, g_io_buf, CURL_IO_BUF_CAP)) > 0) {
                if (write_all_fd(out_fd, g_io_buf, r) < 0) {
                    if (show_err) err_str("curl: write error\n");
                    close(ffd);
                    if (out_need_close) close(out_fd);
                    return 23;
                }
                total_dl += r;
            }
            close(ffd);
            if (out_need_close) close(out_fd);
            if (write_out) emit_write_out(write_out, 0, total_dl, g_eff_url, n_redirs, g_ctype);
            return 0;
        }

        int use_tls = (cur_url.scheme == CURL_SCHEME_HTTPS);
        int ip = 0;
        if (net_resolve(cur_url.host, &ip) < 0) {
            if (show_err) {
                err_str("curl: (6) could not resolve host: ");
                err_str(cur_url.host);
                err_str("\n");
            }
            if (out_need_close && out_fd >= 0) close(out_fd);
            return 6;
        }
        char s_ip[20];
        net_fmt_ip(ip, s_ip);
        if (opt_verbose) {
            dprintf(STDERR_FILENO, "* Resolved %s -> %s\n", cur_url.host, s_ip);
        }

        int fd = m_socket(SOCK_STREAM);
        if (fd < 0) {
            if (show_err) err_str("curl: (7) socket creation failed\n");
            if (out_need_close && out_fd >= 0) close(out_fd);
            return 7;
        }
        if (m_connect(fd, ip, cur_url.port) < 0) {
            close(fd);
            if (show_err) {
                dprintf(STDERR_FILENO, "curl: (7) failed to connect to %s port %d\n",
                        cur_url.host, cur_url.port);
            }
            if (out_need_close && out_fd >= 0) close(out_fd);
            return 7;
        }
        if (opt_verbose) {
            dprintf(STDERR_FILENO, "* Connected to %s (%s) port %d\n",
                    cur_url.host, s_ip, cur_url.port);
        }

        if (use_tls) {
            if (tls_connect(&g_tls, fd, cur_url.host) != TLS_OK) {
                close(fd);
                if (show_err) err_str("curl: (35) TLS 1.3 handshake failed\n");
                if (out_need_close && out_fd >= 0) close(out_fd);
                return 35;
            }
            if (opt_verbose) {
                dprintf(STDERR_FILENO, "* TLS 1.3 handshake complete (TILE_BITOP=%s)\n",
                        crypto_hw_active() ? "hw" : "sw");
            }
        }

        /* Build HTTP request */
        int rp = 0;
        rp = req_append(rp, method);
        rp = req_append(rp, " ");
        rp = req_append(rp, cur_url.path);
        rp = req_append(rp, opt_http10 ? " HTTP/1.0\r\n" : " HTTP/1.1\r\n");

        if (!hdr_list_has(custom_hdrs, n_hdrs, "host:")) {
            rp = req_append(rp, "Host: ");
            rp = req_append(rp, cur_url.host_hdr);
            rp = req_append(rp, "\r\n");
        }
        if (!hdr_list_has(custom_hdrs, n_hdrs, "user-agent:")) {
            rp = req_append(rp, "User-Agent: ");
            rp = req_append(rp, user_agent);
            rp = req_append(rp, "\r\n");
        }
        if (!hdr_list_has(custom_hdrs, n_hdrs, "accept:")) {
            rp = req_append(rp, "Accept: */*\r\n");
        }
        if (has_data && !hdr_list_has(custom_hdrs, n_hdrs, "content-type:")) {
            rp = req_append(rp, "Content-Type: application/x-www-form-urlencoded\r\n");
        }
        if (has_data && !hdr_list_has(custom_hdrs, n_hdrs, "content-length:")) {
            char cl_str[20];
            itoa(data_len, cl_str, 10);
            rp = req_append(rp, "Content-Length: ");
            rp = req_append(rp, cl_str);
            rp = req_append(rp, "\r\n");
        }
        for (i = 0; i < n_hdrs; i++) {
            rp = req_append(rp, custom_hdrs[i]);
            rp = req_append(rp, "\r\n");
        }
        if (!hdr_list_has(custom_hdrs, n_hdrs, "connection:")) {
            rp = req_append(rp, "Connection: close\r\n");
        }
        rp = req_append(rp, "\r\n");

        if (opt_verbose) {
            err_line_pref("> ", g_req_buf, rp);
        }

        if (transport_write_all(fd, use_tls, g_req_buf, rp) < 0 ||
            (has_data && data_len > 0 && transport_write_all(fd, use_tls, g_body_buf, data_len) < 0)) {
            if (use_tls) tls_close(&g_tls);
            close(fd);
            if (show_err) err_str("curl: (55) failed sending request\n");
            if (out_need_close && out_fd >= 0) close(out_fd);
            return 55;
        }

        /* Read response headers */
        int hlen = 0;
        int hend = -1;
        int eof = 0;
        while (hlen < CURL_HDR_BUF_CAP - 1) {
            int r = transport_read(fd, use_tls, g_hdr_buf + hlen, CURL_HDR_BUF_CAP - 1 - hlen);
            if (r <= 0) { eof = 1; break; }
            hlen += r;
            hend = curl_find_header_end(g_hdr_buf, hlen);
            if (hend >= 0) break;
        }
        if (hlen == 0 && eof) {
            if (use_tls) tls_close(&g_tls);
            close(fd);
            if (show_err) err_str("curl: (52) empty reply from server\n");
            if (out_need_close && out_fd >= 0) close(out_fd);
            return 52;
        }

        curl_resp_hdr_t rh;
        int has_http_hdr = 0;
        if (hend >= 0 && curl_parse_headers(g_hdr_buf, hend, &rh) == 0) {
            has_http_hdr = 1;
            final_code = rh.status_code;
            ch_copy(g_ctype, rh.content_type, CURL_CTYPE_CAP);
            if (opt_verbose) {
                err_line_pref("< ", g_hdr_buf, hend);
            }
        }

        /* Follow HTTP redirects when -L is set */
        if (has_http_hdr && opt_follow &&
            (rh.status_code == 301 || rh.status_code == 302 ||
             rh.status_code == 303 || rh.status_code == 307 ||
             rh.status_code == 308) &&
            rh.location[0] != 0) {
            if (opt_include || opt_head) {
                if (out_fd < 0) {
                    out_fd = open_output(out_path, opt_remote_name, cur_url.path, &out_need_close, show_err);
                    if (out_fd < 0) {
                        if (use_tls) tls_close(&g_tls);
                        close(fd);
                        return 23;
                    }
                }
                write_all_fd(out_fd, g_hdr_buf, hend);
            }
            if (use_tls) tls_close(&g_tls);
            close(fd);

            n_redirs++;
            if (n_redirs > opt_max_redirs) {
                if (show_err) {
                    dprintf(STDERR_FILENO, "curl: (47) maximum (%d) redirects followed\n", opt_max_redirs);
                }
                if (out_need_close && out_fd >= 0) close(out_fd);
                return 47;
            }
            curl_url_t next_url;
            if (curl_resolve_redirect(&cur_url, rh.location, &next_url) < 0) {
                if (show_err) {
                    err_str("curl: invalid redirect location: ");
                    err_str(rh.location);
                    err_str("\n");
                }
                if (out_need_close && out_fd >= 0) close(out_fd);
                return 47;
            }
            if (opt_verbose) {
                err_str("* Redirecting to ");
                err_str(rh.location);
                err_str("\n");
            }
            /* RFC 9110: 303 always, and 301/302 on POST, downgrade to GET without body */
            if (rh.status_code == 303 ||
                ((rh.status_code == 301 || rh.status_code == 302) && str_eq_ci(method, "POST"))) {
                method = "GET";
                has_data = 0;
                data_len = 0;
            }
            cur_url = next_url;
            continue;
        }

        /* Fail cleanly on HTTP >= 400 with -f */
        if (has_http_hdr && opt_fail && rh.status_code >= 400) {
            if (use_tls) tls_close(&g_tls);
            close(fd);
            if (show_err) {
                dprintf(STDERR_FILENO, "curl: (22) the requested URL returned error: %d\n", rh.status_code);
            }
            if (out_need_close && out_fd >= 0) close(out_fd);
            return 22;
        }

        if (out_fd < 0) {
            out_fd = open_output(out_path, opt_remote_name, cur_url.path, &out_need_close, show_err);
            if (out_fd < 0) {
                if (use_tls) tls_close(&g_tls);
                close(fd);
                return 23;
            }
        }

        int body_start = 0;
        int is_chunked = 0;
        int has_cl = 0;
        int cl_rem = 0;
        if (has_http_hdr) {
            if (opt_include || opt_head) {
                if (write_all_fd(out_fd, g_hdr_buf, hend) < 0) {
                    if (use_tls) tls_close(&g_tls);
                    close(fd);
                    if (out_need_close) close(out_fd);
                    if (show_err) err_str("curl: write error\n");
                    return 23;
                }
            }
            body_start = hend;
            is_chunked = rh.chunked;
            has_cl = rh.has_content_length;
            cl_rem = rh.content_length;
        }

        /* Emit response body unless HEAD / -I */
        int ret = 0;
        if (!opt_head && !str_eq_ci(method, "HEAD")) {
            curl_chunk_dec_t cd;
            curl_chunk_init(&cd);

            int rem = hlen - body_start;
            if (rem > 0) {
                if (has_cl && !is_chunked && rem > cl_rem) rem = cl_rem;
                if (stream_body_out(out_fd, g_hdr_buf + body_start, rem, is_chunked, &cd, &total_dl, show_err) < 0) {
                    ret = 18;
                }
                if (has_cl && !is_chunked) cl_rem -= rem;
            }

            while (ret == 0 && !eof) {
                if (is_chunked && cd.state == CURL_CHK_DONE) break;
                if (has_cl && !is_chunked && cl_rem <= 0) break;
                int want = CURL_IO_BUF_CAP;
                if (has_cl && !is_chunked && cl_rem < want) want = cl_rem;
                int r = transport_read(fd, use_tls, g_io_buf, want);
                if (r <= 0) break;
                if (stream_body_out(out_fd, g_io_buf, r, is_chunked, &cd, &total_dl, show_err) < 0) {
                    ret = 18;
                    break;
                }
                if (has_cl && !is_chunked) cl_rem -= r;
            }
        }

        if (use_tls) tls_close(&g_tls);
        close(fd);
        if (out_need_close) close(out_fd);
        if (write_out) {
            emit_write_out(write_out, final_code, total_dl, g_eff_url, n_redirs, g_ctype);
        }
        return ret;
    }
}