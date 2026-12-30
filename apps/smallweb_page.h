/* Bounded URL and document helpers for the small web library. */
#ifndef MAYNIX_SMALLWEB_PAGE_H
#define MAYNIX_SMALLWEB_PAGE_H

#define BR_URL 192
#define BR_DOC 8192
#define BR_LINKS 16

static char br_source[BR_DOC];
static char br_text[BR_DOC];
static int br_marks[BR_DOC];
static char br_links[BR_LINKS * BR_URL];
static int br_length;
static int br_nlinks;
static int br_clipped;

static int br_len(const char *s) { int n = 0; while (s[n]) n++; return n; }
static int br_lower(int c) { if (c >= 'A' && c <= 'Z') return c + 32; return c; }
static int br_eq(const char *a, const char *b) {
    int i = 0;
    while (a[i] && b[i] && br_lower(a[i]) == br_lower(b[i])) i++;
    return a[i] == b[i];
}
static int br_same(const char *a, const char *b) {
    int i = 0;
    while (a[i] && a[i] == b[i]) i++;
    return a[i] == b[i];
}
static int br_prefix(const char *s, const char *p) {
    int i = 0;
    while (p[i]) { if (br_lower(s[i]) != br_lower(p[i])) return 0; i++; }
    return 1;
}
static void br_copy(char *d, const char *s, int cap) {
    int i = 0;
    while (i < cap - 1 && s[i]) { d[i] = s[i]; i++; }
    d[i] = 0;
}
static int br_space(int c) { return c == ' ' || c == '\n' || c == '\r' || c == '\t'; }

/* Return 0 for a supported URL, -1 for invalid/oversize/unsupported input.
 * Internal fragments are removed: this small viewer navigates whole pages. */
static int br_url(const char *base, const char *ref, char *out) {
    char tmp[BR_URL];
    int n = 0, i = 0, root = 0, j, start;
    if (!ref[0] || br_len(ref) >= BR_URL) return -1;
    if (br_prefix(ref, "http://") || br_prefix(ref, "https://") || br_prefix(ref, "file://") || br_prefix(ref, "gopher://") || br_prefix(ref, "gemini://") || br_eq(ref, "about:home")) {
        br_copy(tmp, ref, BR_URL);
    } else if (ref[0] == '/' && ref[1] == '/') {
        if (br_len(ref) + 5 >= BR_URL) return -1;
        n = 5;
        if (br_prefix(base, "https://")) n = 6;
        else if (br_prefix(base, "gemini://") || br_prefix(base, "gopher://")) n = 7;
        if (br_len(ref) + n >= BR_URL) return -1;
        br_copy(tmp, base[0] ? base : "http:", n + 1);
        br_copy(tmp + n, ref, BR_URL - n);
    } else {
        while (ref[i] && ref[i] != '/' && ref[i] != '?' && ref[i] != '#') {
            if (ref[i] == ':') return -1;
            i++;
        }
        if (!base[0] || br_eq(base, "about:home")) {
            const char *scheme = ref[0] == '/' ? "file://" : "http://";
            n = br_len(scheme);
            br_copy(tmp, scheme, BR_URL);
        } else {
            if (!br_prefix(base, "http://") && !br_prefix(base, "https://") && !br_prefix(base, "file://") && !br_prefix(base, "gemini://") && !br_prefix(base, "gopher://")) return -1;
            root = (br_prefix(base, "gemini://") || br_prefix(base, "gopher://")) ? 9 : (br_prefix(base, "https://") ? 8 : 7);
            while (base[root] && base[root] != '/' && base[root] != '?' && base[root] != '#') root++;
            n = root;
            if (ref[0] != '/') {
                while (base[n] && (ref[0] == '#' || base[n] != '?') && base[n] != '#') n++;
                if (ref[0] != '?' && ref[0] != '#') {
                    while (n > root && base[n - 1] != '/') n--;
                    if (n == root) { br_copy(tmp, base, root + 1); tmp[n++] = '/'; }
                }
            }
            for (i = 0; i < n && i < BR_URL - 1; i++) {
                if (i < br_len(base)) tmp[i] = base[i];
            }
            tmp[n] = 0;
        }
        if (n + br_len(ref) >= BR_URL) return -1;
        br_copy(tmp + n, ref, BR_URL - n);
    }
    n = 0;
    while (tmp[n] && tmp[n] != '#') n++;
    tmp[n] = 0;
    if (br_eq(tmp, "about:home")) { br_copy(out, tmp, BR_URL); return 0; }
    root = (br_prefix(tmp, "gemini://") || br_prefix(tmp, "gopher://")) ? 9 : (br_prefix(tmp, "https://") ? 8 : 7);
    j = root;
    while (tmp[root] && tmp[root] != '/' && tmp[root] != '?') root++;
    if (!br_prefix(tmp, "file://") && root == j) return -1;
    /* Gopher selectors are opaque: preserve slashes and dot segments. */
    if (br_prefix(tmp, "gopher://")) { br_copy(out, tmp, BR_URL); return 0; }
    if (br_prefix(tmp, "http://") && root == 7) return -1;
    if (br_prefix(tmp, "https://") && root == 8) return -1;
    for (i = 0; i < root; i++) out[i] = tmp[i];
    n = root;
    i = root;
    /* Normalize dot segments without interpreting the query. */
    while (tmp[i] && tmp[i] != '?') {
        if (tmp[i] == '/') i++;
        start = i;
        while (tmp[i] && tmp[i] != '/' && tmp[i] != '?') i++;
        j = i - start;
        if (j == 1 && tmp[start] == '.') continue;
        if (j == 2 && tmp[start] == '.' && tmp[start + 1] == '.') {
            while (n > root && out[n - 1] != '/') n--;
            if (n > root) n--;
        } else {
            if (n >= BR_URL - 1) return -1;
            out[n++] = '/';
            while (j-- > 0) { if (n >= BR_URL - 1) return -1; out[n++] = tmp[start++]; }
        }
    }
    if (n == root) {
        if (n >= BR_URL - 1) return -1;
        out[n++] = '/';
    }
    while (tmp[i]) { if (n >= BR_URL - 1) return -1; out[n++] = tmp[i++]; }
    out[n] = 0;
    return 0;
}

static void br_emit(int c, int link) {
    if (br_length >= BR_DOC - 1) { br_clipped = 1; return; }
    br_text[br_length] = c;
    br_marks[br_length++] = link;
    br_text[br_length] = 0;
}
static void br_break(void) {
    if (br_length && br_text[br_length - 1] != '\n') br_emit('\n', 0);
}

#endif
