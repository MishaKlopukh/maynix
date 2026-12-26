#ifndef MAYNIX_LIBC_STRING_H
#define MAYNIX_LIBC_STRING_H

int  k_isspace(int c);
int  k_isdigit(int c);
int  k_isalpha(int c);
int  k_isalnum(int c);
int  k_strlen(const char *s);
int  k_strcmp(const char *a, const char *b);
int  k_strncmp(const char *a, const char *b, int n);
void k_strncpy(char *dst, const char *src, int maxn);
void k_strcpy(char *dst, const char *src);
int  k_strstr(const char *hay, const char *needle);
int  k_atoi(const char *s);

#endif
