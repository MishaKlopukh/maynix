#ifndef MAYNIX_LIBC_STRING_H
#define MAYNIX_LIBC_STRING_H

int   k_isspace(int c);
int   k_isdigit(int c);
int   k_isalpha(int c);
int   k_isalnum(int c);
int   k_strlen(const char *s);
int   k_strcmp(const char *a, const char *b);
int   k_strncmp(const char *a, const char *b, int n);
void  k_strncpy(char *dst, const char *src, int maxn);
void  k_strcpy(char *dst, const char *src);
void  k_strcat(char *dst, const char *src);
void  k_strncat(char *dst, const char *src, int maxn);
int   k_strchr(const char *s, int ch);
int   k_strrchr(const char *s, int ch);
int   k_strstr(const char *hay, const char *needle);
int   k_atoi(const char *s);
void  k_memcpy(void *dst, const void *src, int n);
void  k_memmove(void *dst, const void *src, int n);
void  k_memset(void *dst, int val, int n);
int   k_memcmp(const void *a, const void *b, int n);

#endif
