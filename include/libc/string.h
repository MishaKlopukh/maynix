#ifndef MAYNIX_LIBC_STRING_H
#define MAYNIX_LIBC_STRING_H

/* Standard C89/POSIX string & memory library */
int   strlen(const char *s);
int   strcmp(const char *a, const char *b);
int   strncmp(const char *a, const char *b, int n);
void  strcpy(char *dst, const char *src);
void  strncpy(char *dst, const char *src, int maxn);
void  strcat(char *dst, const char *src);
void  strncat(char *dst, const char *src, int maxn);
int   strchr(const char *s, int ch);
int   strrchr(const char *s, int ch);
int   strstr(const char *hay, const char *needle);
void  memcpy(void *dst, const void *src, int n);
void  memmove(void *dst, const void *src, int n);
void  memset(void *dst, int val, int n);
int   memcmp(const void *a, const void *b, int n);

int   k_isspace(int c);
int   k_isdigit(int c);
int   k_isalpha(int c);
int   k_isalnum(int c);
int   k_atoi(const char *s);

#endif
