/* ============================================================================
 * curl_http.h — Self-contained URL, HTTP header, and chunked-transfer helpers
 *   Compatible with both MCC (MAYN32 / MAYN64) and host C99 compilers.
 * ============================================================================ */
#ifndef MAYNIX_CURL_HTTP_H
#define MAYNIX_CURL_HTTP_H

#define CURL_SCHEME_HTTP  1
#define CURL_SCHEME_HTTPS 2
#define CURL_SCHEME_FILE  3

#define CURL_HOST_CAP     192
#define CURL_HOSTHDR_CAP  208
#define CURL_PATH_CAP     256
#define CURL_LOC_CAP      320
#define CURL_CTYPE_CAP    96

typedef struct {
    int  scheme;
    char host[CURL_HOST_CAP];
    char host_hdr[CURL_HOSTHDR_CAP];
    int  port;
    char path[CURL_PATH_CAP];
} curl_url_t;

typedef struct {
    int  status_code;
    int  has_content_length;
    int  content_length;
    int  chunked;
    char location[CURL_LOC_CAP];
    char content_type[CURL_CTYPE_CAP];
} curl_resp_hdr_t;

/* Streaming Transfer-Encoding: chunked decoder */
#define CURL_CHK_SIZE      0
#define CURL_CHK_SIZE_EXT  1
#define CURL_CHK_SIZE_LF   2
#define CURL_CHK_DATA      3
#define CURL_CHK_DATA_CR   4
#define CURL_CHK_DATA_LF   5
#define CURL_CHK_TRAILER   6
#define CURL_CHK_DONE      7
#define CURL_CHK_ERR       8

typedef struct {
    int state;
    int remaining;
    int saw_hex;
    int trailer_line_len;
} curl_chunk_dec_t;

static int ch_len(const char *s) {
    int n = 0;
    if (!s) return 0;
    while (s[n]) n++;
    return n;
}

static int ch_lower(int c) {
    if (c >= 'A' && c <= 'Z') return c + 32;
    return c;
}

static int ch_prefix_ci(const char *s, const char *p) {
    int i = 0;
    while (p[i]) {
        if (ch_lower(s[i] & 0xFF) != ch_lower(p[i] & 0xFF)) return 0;
        i++;
    }
    return 1;
}

static int ch_contains_ci(const char *hay, const char *needle) {
    int nlen = ch_len(needle);
    int i = 0;
    if (nlen == 0) return 1;
    while (hay[i]) {
        int j = 0;
        while (j < nlen && hay[i + j] &&
               ch_lower(hay[i + j] & 0xFF) == ch_lower(needle[j] & 0xFF)) {
            j++;
        }
        if (j == nlen) return 1;
        i++;
    }
    return 0;
}

static void ch_copy(char *dst, const char *src, int cap) {
    int i = 0;
    if (cap <= 0) return;
    if (src) {
        while (i < cap - 1 && src[i]) {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = 0;
}

static int ch_hex_digit(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int ch_space(int c) {
    return c == ' ' || c == '\t';
}

/* Normalize dot segments in an absolute HTTP/file path (preserving query string). */
static int curl_normalize_path(const char *in, char *out, int cap) {
    int i = 0, o = 0;
    if (!in || cap < 2) return -1;
    if (in[0] != '/') {
        out[o++] = '/';
    }
    while (in[i] && in[i] != '?' && in[i] != '#') {
        while (in[i] == '/') i++;
        if (!in[i] || in[i] == '?' || in[i] == '#') break;
        int start = i;
        while (in[i] && in[i] != '/' && in[i] != '?' && in[i] != '#') i++;
        int slen = i - start;
        if (slen == 1 && in[start] == '.') {
            continue;
        }
        if (slen == 2 && in[start] == '.' && in[start + 1] == '.') {
            while (o > 0 && out[o - 1] != '/') o--;
            if (o > 0) o--;
            continue;
        }
        if (o >= cap - 1) return -1;
        out[o++] = '/';
        int k;
        for (k = 0; k < slen; k++) {
            if (o >= cap - 1) return -1;
            out[o++] = in[start + k];
        }
    }
    if (o == 0) {
        out[o++] = '/';
    } else if (i > 0 && in[i - 1] == '/' && out[o - 1] != '/' && o < cap - 1) {
        out[o++] = '/';
    }
    while (in[i] && in[i] != '#') {
        if (o >= cap - 1) return -1;
        out[o++] = in[i++];
    }
    out[o] = 0;
    return 0;
}

static void curl_build_host_hdr(curl_url_t *u) {
    int default_port = (u->scheme == CURL_SCHEME_HTTPS) ? 443 : 80;
    ch_copy(u->host_hdr, u->host, CURL_HOSTHDR_CAP);
    if (u->port != default_port) {
        int n = ch_len(u->host_hdr);
        if (n < CURL_HOSTHDR_CAP - 7) {
            u->host_hdr[n++] = ':';
            char tmp[12];
            int k = 0, p = u->port;
            if (p <= 0) {
                tmp[k++] = '0';
            } else {
                while (p > 0 && k < 10) {
                    tmp[k++] = (char)('0' + (p % 10));
                    p /= 10;
                }
            }
            while (k > 0 && n < CURL_HOSTHDR_CAP - 1) {
                u->host_hdr[n++] = tmp[--k];
            }
            u->host_hdr[n] = 0;
        }
    }
}

/* Parse a full or scheme-less URL into curl_url_t. Returns 0 on success, -1 on error. */
static int curl_parse_url(const char *raw, curl_url_t *out) {
    int i = 0, hi = 0;
    char raw_path[CURL_PATH_CAP];
    if (!raw || !raw[0] || !out) return -1;

    out->scheme = 0;
    out->host[0] = 0;
    out->host_hdr[0] = 0;
    out->port = 0;
    out->path[0] = 0;

    if (ch_prefix_ci(raw, "https://")) {
        out->scheme = CURL_SCHEME_HTTPS;
        out->port = 443;
        i = 8;
    } else if (ch_prefix_ci(raw, "http://")) {
        out->scheme = CURL_SCHEME_HTTP;
        out->port = 80;
        i = 7;
    } else if (ch_prefix_ci(raw, "file://")) {
        out->scheme = CURL_SCHEME_FILE;
        i = 7;
        if (raw[i] != '/') return -1;
        /* Strip #fragment for local files */
        int p = 0;
        while (raw[i] && raw[i] != '#') {
            if (p >= CURL_PATH_CAP - 1) return -1;
            out->path[p++] = raw[i++];
        }
        out->path[p] = 0;
        return 0;
    } else {
        /* Reject unknown schemes like ftp:// before defaulting to http:// */
        int k = 0;
        while (raw[k] && raw[k] != '/' && raw[k] != '?' && raw[k] != '#' && raw[k] != ':') k++;
        if (raw[k] == ':' && raw[k + 1] == '/' && raw[k + 2] == '/') return -1;
        out->scheme = CURL_SCHEME_HTTP;
        out->port = 80;
        i = 0;
    }

    while (raw[i] && raw[i] != ':' && raw[i] != '/' && raw[i] != '?' && raw[i] != '#') {
        int c = raw[i] & 0xFF;
        if (c <= 32 || c > 126 || c == '@') return -1;
        if (hi >= CURL_HOST_CAP - 1) return -1;
        out->host[hi++] = (char)c;
        i++;
    }
    out->host[hi] = 0;
    if (hi == 0) return -1;

    if (raw[i] == ':') {
        int port = 0, got = 0;
        i++;
        while (raw[i] >= '0' && raw[i] <= '9') {
            port = port * 10 + (raw[i] - '0');
            if (port > 65535) return -1;
            got = 1;
            i++;
        }
        if (!got || port < 1 || (raw[i] && raw[i] != '/' && raw[i] != '?' && raw[i] != '#')) {
            return -1;
        }
        out->port = port;
    }

    if (raw[i] == 0 || raw[i] == '#') {
        out->path[0] = '/';
        out->path[1] = 0;
    } else {
        int pi = 0;
        if (raw[i] == '?') {
            raw_path[pi++] = '/';
        }
        while (raw[i] && raw[i] != '#') {
            int c = raw[i] & 0xFF;
            if (c <= 32 || c > 126) return -1;
            if (pi >= CURL_PATH_CAP - 1) return -1;
            raw_path[pi++] = (char)c;
            i++;
        }
        raw_path[pi] = 0;
        if (curl_normalize_path(raw_path, out->path, CURL_PATH_CAP) < 0) return -1;
    }

    curl_build_host_hdr(out);
    return 0;
}

/* Format effective URL string into out buffer. */
static void curl_format_url(const curl_url_t *u, char *out, int cap) {
    const char *scheme = (u->scheme == CURL_SCHEME_HTTPS) ? "https://"
                       : (u->scheme == CURL_SCHEME_FILE)  ? "file://"
                       : "http://";
    int o = 0, i = 0;
    if (cap <= 0) return;
    while (scheme[i] && o < cap - 1) out[o++] = scheme[i++];
    if (u->scheme != CURL_SCHEME_FILE) {
        i = 0;
        while (u->host_hdr[i] && o < cap - 1) out[o++] = u->host_hdr[i++];
    }
    i = 0;
    while (u->path[i] && o < cap - 1) out[o++] = u->path[i++];
    out[o] = 0;
}

/* Resolve an HTTP Location header against base URL into out URL. */
static int curl_resolve_redirect(const curl_url_t *base, const char *loc, curl_url_t *out) {
    if (!base || !loc || !loc[0] || !out) return -1;
    if (ch_prefix_ci(loc, "http://") || ch_prefix_ci(loc, "https://") || ch_prefix_ci(loc, "file://")) {
        return curl_parse_url(loc, out);
    }
    if (loc[0] == '/' && loc[1] == '/') {
        char full[CURL_LOC_CAP + 16];
        const char *sc = (base->scheme == CURL_SCHEME_HTTPS) ? "https:" : "http:";
        int o = 0, i = 0;
        while (sc[i] && o < CURL_LOC_CAP + 14) full[o++] = sc[i++];
        i = 0;
        while (loc[i] && o < CURL_LOC_CAP + 14) full[o++] = loc[i++];
        full[o] = 0;
        return curl_parse_url(full, out);
    }

    *out = *base;
    if (loc[0] == '/') {
        return curl_normalize_path(loc, out->path, CURL_PATH_CAP);
    }

    char combined[CURL_PATH_CAP];
    int o = 0, i = 0;
    if (loc[0] == '?') {
        while (base->path[i] && base->path[i] != '?' && o < CURL_PATH_CAP - 1) {
            combined[o++] = base->path[i++];
        }
    } else {
        int last_sl = -1;
        while (base->path[i] && base->path[i] != '?') {
            if (base->path[i] == '/') last_sl = i;
            i++;
        }
        int keep = (last_sl >= 0) ? (last_sl + 1) : 0;
        if (keep == 0) combined[o++] = '/';
        for (i = 0; i < keep && o < CURL_PATH_CAP - 1; i++) {
            combined[o++] = base->path[i];
        }
    }
    i = 0;
    while (loc[i] && loc[i] != '#') {
        int c = loc[i] & 0xFF;
        if (c <= 32 || c > 126) return -1;
        if (o >= CURL_PATH_CAP - 1) return -1;
        combined[o++] = (char)c;
        i++;
    }
    combined[o] = 0;
    return curl_normalize_path(combined, out->path, CURL_PATH_CAP);
}

/* Return index of first body byte after \r\n\r\n (or \n\n), or -1 if incomplete. */
static int curl_find_header_end(const char *buf, int len) {
    int i;
    for (i = 0; i + 1 < len; i++) {
        if (buf[i] == '\n' && buf[i + 1] == '\n') return i + 2;
        if (i + 3 < len &&
            buf[i] == '\r' && buf[i + 1] == '\n' &&
            buf[i + 2] == '\r' && buf[i + 3] == '\n') {
            return i + 4;
        }
    }
    return -1;
}

/* Parse status code from HTTP response line; returns -1 if not HTTP/1.x. */
static int curl_parse_status(const char *hdr, int len) {
    int i = 0, code = 0, d = 0;
    if (len < 12 || !ch_prefix_ci(hdr, "HTTP/")) return -1;
    while (i < len && hdr[i] != ' ' && hdr[i] != '\n' && hdr[i] != '\r') i++;
    while (i < len && hdr[i] == ' ') i++;
    while (i < len && hdr[i] >= '0' && hdr[i] <= '9' && d < 3) {
        code = code * 10 + (hdr[i] - '0');
        d++;
        i++;
    }
    if (d != 3) return -1;
    return code;
}

/* Parse HTTP status line and key response headers from [0..hdr_len). */
static int curl_parse_headers(const char *hdr, int hdr_len, curl_resp_hdr_t *out) {
    int pos = 0;
    out->status_code = curl_parse_status(hdr, hdr_len);
    out->has_content_length = 0;
    out->content_length = 0;
    out->chunked = 0;
    out->location[0] = 0;
    out->content_type[0] = 0;
    if (out->status_code < 0) return -1;

    /* Skip status line */
    while (pos < hdr_len && hdr[pos] != '\n') pos++;
    if (pos < hdr_len) pos++;

    while (pos < hdr_len) {
        int line_start = pos;
        int line_end = pos;
        while (line_end < hdr_len && hdr[line_end] != '\n') line_end++;
        int content_end = line_end;
        if (content_end > line_start && hdr[content_end - 1] == '\r') content_end--;
        pos = (line_end < hdr_len) ? (line_end + 1) : hdr_len;
        if (content_end == line_start) break;

        int colon = line_start;
        while (colon < content_end && hdr[colon] != ':') colon++;
        if (colon >= content_end) continue;

        int val_start = colon + 1;
        while (val_start < content_end && ch_space(hdr[val_start] & 0xFF)) val_start++;
        int val_end = content_end;
        while (val_end > val_start && ch_space(hdr[val_end - 1] & 0xFF)) val_end--;

        char name[32];
        int ni = 0, k;
        for (k = line_start; k < colon && ni < 31; k++) name[ni++] = (char)ch_lower(hdr[k] & 0xFF);
        name[ni] = 0;

        char val[CURL_LOC_CAP];
        int vi = 0;
        for (k = val_start; k < val_end && vi < CURL_LOC_CAP - 1; k++) val[vi++] = hdr[k];
        val[vi] = 0;

        if (ch_prefix_ci(name, "location") && name[8] == 0) {
            ch_copy(out->location, val, CURL_LOC_CAP);
        } else if (ch_prefix_ci(name, "content-type") && name[12] == 0) {
            ch_copy(out->content_type, val, CURL_CTYPE_CAP);
        } else if (ch_prefix_ci(name, "content-length") && name[14] == 0) {
            int cl = 0, ok = 0;
            for (k = 0; val[k]; k++) {
                if (val[k] < '0' || val[k] > '9') { ok = 0; break; }
                cl = cl * 10 + (val[k] - '0');
                ok = 1;
            }
            if (ok) {
                out->has_content_length = 1;
                out->content_length = cl;
            }
        } else if (ch_prefix_ci(name, "transfer-encoding") && name[17] == 0) {
            if (ch_contains_ci(val, "chunked")) {
                out->chunked = 1;
            }
        }
    }
    return 0;
}

static void curl_chunk_init(curl_chunk_dec_t *d) {
    d->state = CURL_CHK_SIZE;
    d->remaining = 0;
    d->saw_hex = 0;
    d->trailer_line_len = 0;
}

/* Decode up to in_len bytes of chunked transfer encoding into out (cap >= in_len).
 * Returns number of decoded bytes written to out, or -1 on malformed framing. */
static int curl_chunk_decode(curl_chunk_dec_t *d, const char *in, int in_len, char *out, int out_cap) {
    int i = 0, o = 0;
    while (i < in_len && d->state != CURL_CHK_DONE && d->state != CURL_CHK_ERR) {
        int c = in[i++] & 0xFF;
        if (d->state == CURL_CHK_SIZE) {
            int h = ch_hex_digit(c);
            if (h >= 0) {
                d->remaining = (d->remaining << 4) | h;
                d->saw_hex = 1;
            } else if (c == ';') {
                if (!d->saw_hex) { d->state = CURL_CHK_ERR; return -1; }
                d->state = CURL_CHK_SIZE_EXT;
            } else if (c == '\r') {
                if (!d->saw_hex) { d->state = CURL_CHK_ERR; return -1; }
                d->state = CURL_CHK_SIZE_LF;
            } else if (c == '\n') {
                if (!d->saw_hex) { d->state = CURL_CHK_ERR; return -1; }
                if (d->remaining == 0) { d->state = CURL_CHK_TRAILER; d->trailer_line_len = 0; }
                else d->state = CURL_CHK_DATA;
            } else if (c == ' ' || c == '\t') {
                if (!d->saw_hex) { d->state = CURL_CHK_ERR; return -1; }
                d->state = CURL_CHK_SIZE_EXT;
            } else {
                d->state = CURL_CHK_ERR;
                return -1;
            }
        } else if (d->state == CURL_CHK_SIZE_EXT) {
            if (c == '\r') d->state = CURL_CHK_SIZE_LF;
            else if (c == '\n') {
                if (d->remaining == 0) { d->state = CURL_CHK_TRAILER; d->trailer_line_len = 0; }
                else d->state = CURL_CHK_DATA;
            }
        } else if (d->state == CURL_CHK_SIZE_LF) {
            if (c != '\n') { d->state = CURL_CHK_ERR; return -1; }
            if (d->remaining == 0) { d->state = CURL_CHK_TRAILER; d->trailer_line_len = 0; }
            else d->state = CURL_CHK_DATA;
        } else if (d->state == CURL_CHK_DATA) {
            if (o < out_cap) out[o++] = (char)c;
            d->remaining--;
            if (d->remaining == 0) d->state = CURL_CHK_DATA_CR;
        } else if (d->state == CURL_CHK_DATA_CR) {
            if (c == '\r') d->state = CURL_CHK_DATA_LF;
            else if (c == '\n') {
                d->state = CURL_CHK_SIZE;
                d->remaining = 0;
                d->saw_hex = 0;
            } else {
                d->state = CURL_CHK_ERR;
                return -1;
            }
        } else if (d->state == CURL_CHK_DATA_LF) {
            if (c != '\n') { d->state = CURL_CHK_ERR; return -1; }
            d->state = CURL_CHK_SIZE;
            d->remaining = 0;
            d->saw_hex = 0;
        } else if (d->state == CURL_CHK_TRAILER) {
            if (c == '\r') continue;
            if (c == '\n') {
                if (d->trailer_line_len == 0) d->state = CURL_CHK_DONE;
                else d->trailer_line_len = 0;
            } else {
                d->trailer_line_len++;
            }
        }
    }
    return o;
}

/* Extract default remote filename from URL path for -O. */
static void curl_remote_name(const char *path, char *out, int cap) {
    int end = 0, last_sl = -1, i;
    while (path[end] && path[end] != '?') {
        if (path[end] == '/') last_sl = end;
        end++;
    }
    int start = last_sl + 1;
    if (start >= end) {
        ch_copy(out, "index.html", cap);
        return;
    }
    i = 0;
    while (start + i < end && i < cap - 1) {
        out[i] = path[start + i];
        i++;
    }
    out[i] = 0;
}

#endif /* MAYNIX_CURL_HTTP_H */