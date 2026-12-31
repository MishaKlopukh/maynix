/* Bounded Gopher menus and Gemtext, independent of the display frontend. */
#ifndef MAYNIX_SMALLWEB_PROTOCOL_H
#define MAYNIX_SMALLWEB_PROTOCOL_H
#include "smallweb_page.h"

static int sw_hex(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    c = br_lower(c);
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}
static int sw_add(char *out, const char *s) {
    int n = br_len(out), k = br_len(s);
    if (n + k >= BR_URL) return -1;
    br_copy(out + n, s, BR_URL - n); return 0;
}
static int sw_link(const char *base, const char *ref) {
    if (br_nlinks >= BR_LINKS || br_url(base, ref, &br_links[br_nlinks * BR_URL]) < 0) return 0;
    return ++br_nlinks;
}
static void sw_emit(int c, int mark) {
    /* Never allow remote text to inject terminal escape/control sequences. */
    if (c == '\t') c = ' ';
    if (c != '\n' && (c < 32 || c > 126)) c = '?';
    br_emit(c, mark);
}
static void sw_parse(const char *base, int mode) {
    int i = 0, pre = 0;
    br_length = 0; br_nlinks = 0; br_clipped = 0;
    while (br_source[i]) {
        int start = i, end, j, mark = 0;
        char ref[BR_URL];
        while (br_source[i] && br_source[i] != '\n') i++;
        end = i;
        if (end > start && br_source[end - 1] == '\r') end--;
        if (br_source[i]) i++;
        if ((mode == 1 || mode == 2) && end - start == 1 && br_source[start] == '.') break;
        j = start;
        if (mode == 3 && end - start >= 3 && br_prefix(br_source + start, "```")) { pre = !pre; continue; }
        if (mode == 3 && !pre && end - start >= 2 && br_source[start] == '=' && br_source[start + 1] == '>') {
            int n = 0, overflow = 0;
            j += 2;
            while (j < end && br_space(br_source[j])) j++;
            while (j < end && !br_space(br_source[j])) {
                if (n < BR_URL - 1) ref[n++] = br_source[j]; else overflow = 1;
                j++;
            }
            ref[n] = 0;
            if (n && !overflow) mark = sw_link(base, ref);
            while (j < end && br_space(br_source[j])) j++;
            if (j == end) { int k; for (k = 0; ref[k]; k++) sw_emit(ref[k], mark); }
        } else if (mode == 1) {
            char field[4 * BR_URL];
            int f = 0, n = 0, k, type = br_source[start];
            j++;
            for (k = j; k < end && f < 4; k++) {
                if (br_source[k] == '\t') {
                    field[f * BR_URL + n] = 0; f++; n = 0;
                } else if (n < BR_URL - 1) field[f * BR_URL + n++] = br_source[k];
                else break;
            }
            if (f < 4) field[f * BR_URL + n] = 0;
            if (k == end && f >= 3 && (type == '0' || type == '1' || type == '7' || type == 'h')) {
                ref[0] = 0;
                if (type == 'h' && br_prefix(field + BR_URL, "URL:")) br_copy(ref, field + BR_URL + 4, BR_URL);
                else {
                    char t[3]; t[0] = '/'; t[1] = type; t[2] = 0;
                    br_copy(ref, "gopher://", BR_URL);
                    if (sw_add(ref, field + 2 * BR_URL) < 0 || sw_add(ref, ":") < 0 ||
                        sw_add(ref, field + 3 * BR_URL) < 0 || sw_add(ref, t) < 0) ref[0] = 0;
                    /* Percent-encode selectors, including opaque '?' and '#'. */
                    for (k = 0; ref[0] && field[BR_URL + k]; k++) {
                        char enc[4]; int c = field[BR_URL + k] & 255;
                        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                            (c >= '0' && c <= '9') || c == '/' || c == '-' || c == '_' || c == '.') {
                            enc[0] = c; enc[1] = 0;
                        } else { enc[0] = '%'; enc[1] = "0123456789ABCDEF"[c >> 4]; enc[2] = "0123456789ABCDEF"[c & 15]; enc[3] = 0; }
                        if (sw_add(ref, enc) < 0) ref[0] = 0;
                    }
                }
                if (ref[0]) mark = sw_link(base, ref);
            }
            while (j < end && br_source[j] != '\t') sw_emit(br_source[j++], mark);
            j = end;
        } else if (mode == 2 && end - start >= 2 && br_source[start] == '.' && br_source[start + 1] == '.') j++;
        while (j < end) sw_emit(br_source[j++], mark);
        br_emit('\n', 0);
    }
}
#endif
