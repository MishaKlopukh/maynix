#ifndef MAYNIX_IO_H
#define MAYNIX_IO_H

#include "../include/maynix/hw.h"
#include "fs.h"

void io_reset(void);
void k_putc(int ch);
int  k_getc_in(void);
void k_puts(const char *s);
void k_putint(int n);
void k_readline_console(char *buf, int maxn);

#endif
