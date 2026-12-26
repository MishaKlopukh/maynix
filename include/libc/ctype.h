#ifndef MAYNIX_LIBC_CTYPE_H
#define MAYNIX_LIBC_CTYPE_H

/* Standard C89 character classification */
static int isspace(int c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }
static int isdigit(int c) { return c >= '0' && c <= '9'; }
static int isupper(int c) { return c >= 'A' && c <= 'Z'; }
static int islower(int c) { return c >= 'a' && c <= 'z'; }
static int isalpha(int c) { return islower(c) || isupper(c); }
static int isalnum(int c) { return isalpha(c) || isdigit(c); }
static int isxdigit(int c) {
    return isdigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}
static int isprint(int c) { return c >= 32 && c < 127; }
static int ispunct(int c) { return isprint(c) && !isalnum(c) && c != ' '; }
static int toupper(int c) { return islower(c) ? (c - 32) : c; }
static int tolower(int c) { return isupper(c) ? (c + 32) : c; }

/* Legacy aliases */
#define u_isspace  isspace
#define u_isdigit  isdigit
#define u_isupper  isupper
#define u_islower  islower
#define u_isalpha  isalpha
#define u_isalnum  isalnum
#define u_isxdigit isxdigit
#define u_isprint  isprint
#define u_ispunct  ispunct
#define u_toupper  toupper
#define u_tolower  tolower

#endif
