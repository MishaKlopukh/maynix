#ifndef MAYNIX_LIBC_CTYPE_H
#define MAYNIX_LIBC_CTYPE_H

static int u_isspace(int c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }
static int u_isdigit(int c) { return c >= '0' && c <= '9'; }
static int u_isupper(int c) { return c >= 'A' && c <= 'Z'; }
static int u_islower(int c) { return c >= 'a' && c <= 'z'; }
static int u_isalpha(int c) { return u_islower(c) || u_isupper(c); }
static int u_isalnum(int c) { return u_isalpha(c) || u_isdigit(c); }
static int u_isxdigit(int c) {
    return u_isdigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}
static int u_isprint(int c) { return c >= 32 && c < 127; }
static int u_ispunct(int c) { return u_isprint(c) && !u_isalnum(c) && c != ' '; }
static int u_toupper(int c) { return u_islower(c) ? (c - 32) : c; }
static int u_tolower(int c) { return u_isupper(c) ? (c + 32) : c; }

#endif
