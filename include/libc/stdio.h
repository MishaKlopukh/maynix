#ifndef MAYNIX_LIBC_STDIO_H
#define MAYNIX_LIBC_STDIO_H

#include "unistd.h"

void u_putc(int c);
void u_puts(const char *s);
void u_putint(int n);
void u_puthex(int v, int nibs);
int  u_getc(void);
int  u_printf(const char *fmt, ...);
int  u_snprintf(char *buf, int cap, const char *fmt, ...);
int  u_read_file(const char *path, char *buf, int cap);
int  u_write_file(const char *path, const char *buf, int len);

#endif
