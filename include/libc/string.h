#ifndef MAYNIX_LIBC_STRING_H
#define MAYNIX_LIBC_STRING_H

static int k_isspace(int c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

static int k_isdigit(int c) {
    return c >= '0' && c <= '9';
}

static int k_isalpha(int c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static int k_isalnum(int c) {
    return k_isalpha(c) || k_isdigit(c);
}

static int k_strlen(const char *s) {
    int n = 0;
    while (s[n]) n++;
    return n;
}

static int k_strcmp(const char *a, const char *b) {
    int i = 0;
    while (a[i] && b[i] && a[i] == b[i]) i++;
    return a[i] - b[i];
}

static int k_strncmp(const char *a, const char *b, int n) {
    int i;
    for (i = 0; i < n; i++) {
        if (a[i] != b[i] || a[i] == 0) return a[i] - b[i];
    }
    return 0;
}

static void k_strncpy(char *dst, const char *src, int maxn) {
    int i = 0;
    while (i < maxn - 1 && src[i]) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}

static void k_strcpy(char *dst, const char *src) {
    int i = 0;
    while (src[i]) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}

static int k_strstr(const char *hay, const char *needle) {
    int hlen = k_strlen(hay);
    int nlen = k_strlen(needle);
    int i, j;
    if (nlen == 0) return 0;
    for (i = 0; i <= hlen - nlen; i++) {
        int ok = 1;
        for (j = 0; j < nlen; j++) {
            if (hay[i + j] != needle[j]) { ok = 0; break; }
        }
        if (ok) return i;
    }
    return -1;
}

static int k_atoi(const char *s) {
    int sign = 1;
    int v = 0;
    int i = 0;
    while (k_isspace(s[i])) i++;
    if (s[i] == '-') { sign = -1; i++; }
    else if (s[i] == '+') i++;
    while (k_isdigit(s[i])) {
        v = v * 10 + (s[i] - '0');
        i++;
    }
    return v * sign;
}

#endif
