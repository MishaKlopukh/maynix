#include "../include/libc/string.h"

int k_isspace(int c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

int k_isdigit(int c) {
    return c >= '0' && c <= '9';
}

int k_isalpha(int c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

int k_isalnum(int c) {
    return k_isalpha(c) || k_isdigit(c);
}

int k_strlen(const char *s) {
    int n = 0;
    while (s[n]) n++;
    return n;
}

int k_strcmp(const char *a, const char *b) {
    int i = 0;
    while (a[i] && b[i] && a[i] == b[i]) i++;
    return a[i] - b[i];
}

int k_strncmp(const char *a, const char *b, int n) {
    int i;
    for (i = 0; i < n; i++) {
        if (a[i] != b[i] || a[i] == 0) return a[i] - b[i];
    }
    return 0;
}

void k_strncpy(char *dst, const char *src, int maxn) {
    int i = 0;
    while (i < maxn - 1 && src[i]) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}

void k_strcpy(char *dst, const char *src) {
    int i = 0;
    while (src[i]) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}

void k_strcat(char *dst, const char *src) {
    int d = k_strlen(dst), i = 0;
    while (src[i]) { dst[d++] = src[i++]; }
    dst[d] = 0;
}

void k_strncat(char *dst, const char *src, int maxn) {
    int d = k_strlen(dst), i = 0;
    while (src[i] && d < maxn - 1) { dst[d++] = src[i++]; }
    dst[d] = 0;
}

int k_strchr(const char *s, int ch) {
    int i = 0;
    while (s[i]) { if (s[i] == ch) return i; i++; }
    return (ch == 0) ? i : -1;
}

int k_strrchr(const char *s, int ch) {
    int i = 0, last = -1;
    while (s[i]) { if (s[i] == ch) last = i; i++; }
    return (ch == 0) ? i : last;
}

void k_memcpy(void *dst, const void *src, int n) {
    int *d = (int *)dst;
    const int *s = (const int *)src;
    int i;
    for (i = 0; i < n; i++) d[i] = s[i];
}

void k_memmove(void *dst, const void *src, int n) {
    int *d = (int *)dst;
    const int *s = (const int *)src;
    int i;
    if ((int)d < (int)s) {
        for (i = 0; i < n; i++) d[i] = s[i];
    } else if ((int)d > (int)s) {
        for (i = n - 1; i >= 0; i--) d[i] = s[i];
    }
}

void k_memset(void *dst, int val, int n) {
    int *d = (int *)dst;
    int i;
    for (i = 0; i < n; i++) d[i] = val;
}

int k_memcmp(const void *a, const void *b, int n) {
    const int *pa = (const int *)a;
    const int *pb = (const int *)b;
    int i;
    for (i = 0; i < n; i++) {
        if (pa[i] != pb[i]) return pa[i] - pb[i];
    }
    return 0;
}

int k_strstr(const char *hay, const char *needle) {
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

int k_atoi(const char *s) {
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
