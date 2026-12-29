#ifndef MAYNIX_LIBC_STDLIB_H
#define MAYNIX_LIBC_STDLIB_H

/* Standard C89 general utilities & SHRAM-banked heap allocator */
int   atoi(const char *s);
int   strtol(const char *s, int base);
void  itoa(int val, char *buf, int base);
int   abs(int x);
void  srand(int seed);
int   rand(void);
void *malloc(int words);
void *calloc(int count, int words);
void *realloc(void *ptr, int new_words);
void  free(void *ptr);
char *strdup(const char *s);
char *strndup(const char *s, int n);
char *getenv(const char *name);
int   setenv(const char *name, const char *val, int overwrite);
int   unsetenv(const char *name);
int   env_at(int idx, char *buf, int cap);

/* Legacy aliases */
#define u_atoi   atoi
#define u_strtol strtol
#define u_itoa   itoa
#define u_abs    abs
#define u_srand  srand
#define u_rand   rand
#define u_malloc malloc
#define u_calloc calloc
#define u_free   free

int   u_min(int a, int b);
int   u_max(int a, int b);

#endif
