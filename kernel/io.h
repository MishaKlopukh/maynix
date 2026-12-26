#ifndef MAYNIX_IO_H
#define MAYNIX_IO_H

#include "fs.h"

#define IO_CONSOLE 0
#define IO_PIPE    1
#define IO_FILE    2
#define IO_NULL    3
#define IO_TERM    4

#define PIPE_CAP   512
#define TERM_COLS  26
#define TERM_ROWS  11

extern int  g_out_mode;
extern int  g_out_ino;
extern int  g_in_mode;
extern int  g_in_ino;
extern int  g_in_pos;
extern char g_pipe_a[PIPE_CAP];
extern int  g_pipe_a_len;
extern char g_pipe_b[PIPE_CAP];
extern int  g_pipe_b_len;
extern char g_term_buf[286];
extern int  g_term_cx;
extern int  g_term_cy;

void term_scroll(void);
void term_clear(void);
void term_putc(int ch);
void io_reset(void);
void k_putc(int ch);
int  k_getc_in(void);
void k_puts(const char *s);
void k_putint(int n);
void k_readline_console(char *buf, int maxn);

#endif
