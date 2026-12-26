#ifndef MAYNIX_LIBC_STDLIB_H
#define MAYNIX_LIBC_STDLIB_H

int   u_atoi(const char *s);
int   u_strtol(const char *s, int base);
void  u_itoa(int val, char *buf, int base);
int   u_abs(int x);
int   u_min(int a, int b);
int   u_max(int a, int b);
void  u_srand(int seed);
int   u_rand(void);
void *u_malloc(int words);
void *u_calloc(int count, int words);
void  u_free(void *ptr);

#endif
