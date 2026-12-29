#ifndef MAYNIX_LIBC_STDIO_H
#define MAYNIX_LIBC_STDIO_H

#include "unistd.h"

/* Standard C89 console & formatted I/O */
void putchar(int c);
void puts(const char *s);
int  getchar(void);
int  printf(const char *fmt, ...);
int  dprintf(int fd, const char *fmt, ...);
int  snprintf(char *buf, int cap, const char *fmt, ...);

/* Convenience helpers */
void u_putint(int n);
void u_puthex(int v, int nibs);
int  u_read_file(const char *path, char *buf, int cap);
int  u_write_file(const char *path, const char *buf, int len);

/* Legacy aliases */
#define u_putc     putchar
#define u_puts     puts
#define u_getc     getchar
#define u_printf   printf
#define u_snprintf snprintf

#endif
