/* Bounded URL and HTML helpers shared with the host regression tests. */
#ifndef MAYNIX_BROWSER_PAGE_H
#define MAYNIX_BROWSER_PAGE_H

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
    if (br_prefix(ref, "http://") || br_prefix(ref, "https://") || br_prefix(ref, "file://") || br_eq(ref, "about:home")) {
        br_copy(tmp, ref, BR_URL);
    } else if (ref[0] == '/' && ref[1] == '/') {
        if (br_len(ref) + 5 >= BR_URL) return -1;
        br_copy(tmp, "http:", BR_URL);
        br_copy(tmp + 5, ref, BR_URL - 5);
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
            if (!br_prefix(base, "http://") && !br_prefix(base, "https://") && !br_prefix(base, "file://")) return -1;
            root = br_prefix(base, "https://") ? 8 : 7;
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
    root = br_prefix(tmp, "https://") ? 8 : 7;
    while (tmp[root] && tmp[root] != '/' && tmp[root] != '?') root++;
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
static int br_block(const char *t) {
    return br_eq(t, "p") || br_eq(t, "div") || br_eq(t, "br") ||
           br_eq(t, "li") || br_eq(t, "tr") || br_eq(t, "hr") ||
           br_eq(t, "ul") || br_eq(t, "ol") || br_eq(t, "pre") ||
           (t[0] == 'h' && t[1] >= '1' && t[1] <= '6' && !t[2]);
}

static void br_parse(const char *base, int html) {
    int i = 0, link = 0, hidden = 0, pre = 0, pending = 0;
    char hide_tag[16];
    br_length = 0; br_nlinks = 0; br_clipped = 0; hide_tag[0] = 0;
    while (br_source[i]) {
        int c = br_source[i++];
        if (html && c == '<') {
            char tag[16], href[BR_URL];
            int k = 0, closing = 0;
            href[0] = 0;
            if (br_prefix(br_source + i, "!--")) {
                i += 3;
                while (br_source[i] && !br_prefix(br_source + i, "-->")) i++;
                if (br_source[i]) i += 3;
                continue;
            }
            if (br_source[i] == '/') { closing = 1; i++; }
            while (br_source[i] && !br_space(br_source[i]) && br_source[i] != '>' && br_source[i] != '/') {
                if (k < 15) tag[k++] = br_lower(br_source[i]);
                i++;
            }
            tag[k] = 0;
            while (br_source[i] && br_source[i] != '>') {
                char attr[16]; int quote = 0;
                while (br_space(br_source[i]) || br_source[i] == '/') i++;
                k = 0;
                while (br_source[i] && !br_space(br_source[i]) && br_source[i] != '=' && br_source[i] != '>') {
                    if (k < 15) attr[k++] = br_lower(br_source[i]);
                    i++;
                }
                attr[k] = 0;
                while (br_space(br_source[i])) i++;
                if (br_source[i] != '=') continue;
                i++;
                while (br_space(br_source[i])) i++;
                if (br_source[i] == '\'' || br_source[i] == '"') quote = br_source[i++];
                k = 0;
                while (br_source[i] && ((quote && br_source[i] != quote) ||
                       (!quote && !br_space(br_source[i]) && br_source[i] != '>'))) {
                    if (br_eq(attr, "href")) {
                        if (k < BR_URL - 1) href[k] = br_source[i];
                        k++;
                    }
                    i++;
                }
                if (br_eq(attr, "href")) {
                    if (k < BR_URL) href[k] = 0;
                    else href[0] = 0;
                }
                if (quote && br_source[i]) i++;
            }
            if (br_source[i]) i++;
            if (hidden) {
                if (closing && br_eq(tag, hide_tag)) hidden = 0;
                continue;
            }
            if (!closing && (br_eq(tag, "head") || br_eq(tag, "script") || br_eq(tag, "style"))) {
                hidden = 1; br_copy(hide_tag, tag, 16); continue;
            }
            if (br_block(tag)) { br_break(); pending = 0; }
            if (br_eq(tag, "pre")) pre = !closing;
            if (!closing && br_eq(tag, "li")) { br_emit('*', 0); br_emit(' ', 0); }
            if (br_eq(tag, "a")) {
                link = 0;
                if (!closing && href[0] && br_nlinks < BR_LINKS &&
                    br_url(base, href, &br_links[br_nlinks * BR_URL]) == 0) link = ++br_nlinks;
            }
            continue;
        }
        if (hidden) continue;
        if (html && c == '&') {
            char ent[12]; int k = 0, j = i, value = 0, radix = 10;
            while (br_source[j] && br_source[j] != ';' && k < 11 && !br_space(br_source[j])) ent[k++] = br_source[j++];
            ent[k] = 0;
            if (br_source[j] == ';') {
                if (br_eq(ent, "amp")) value = '&';
                else if (br_eq(ent, "lt")) value = '<';
                else if (br_eq(ent, "gt")) value = '>';
                else if (br_eq(ent, "quot")) value = '"';
                else if (br_eq(ent, "apos")) value = '\'';
                else if (br_eq(ent, "nbsp")) value = ' ';
                else if (ent[0] == '#') {
                    k = 1;
                    if (ent[k] == 'x' || ent[k] == 'X') { radix = 16; k++; }
                    while (ent[k]) {
                        int d = br_lower(ent[k++]);
                        if (d >= '0' && d <= '9') d -= '0';
                        else if (d >= 'a' && d <= 'f') d = d - 'a' + 10;
                        else { value = 0; break; }
                        if (d >= radix || value > 126) { value = 0; break; }
                        value = value * radix + d;
                    }
                }
                if (value > 0 && value < 127) { c = value; i = j + 1; }
            }
        }
        if (html && !pre && br_space(c)) { pending = 1; continue; }
        if (pending && br_length && br_text[br_length - 1] != '\n') br_emit(' ', link);
        pending = 0;
        if (c == '\r') continue;
        if (c == '\t') c = ' ';
        if (c < 32 && c != '\n') c = ' ';
        if (c > 126) c = '?';
        br_emit(c, link);
    }
}
#endif
