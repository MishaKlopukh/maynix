#include "io.h"
#include "../user/wm.h"

int  g_out_mode;
int  g_out_ino;
int  g_in_mode;
int  g_in_ino;
int  g_in_pos;

char g_pipe_a[PIPE_CAP];
int  g_pipe_a_len;
char g_pipe_b[PIPE_CAP];
int  g_pipe_b_len;

void io_reset(void) {
    g_out_mode = IO_CONSOLE;
    g_out_ino  = -1;
    g_in_mode  = IO_CONSOLE;
    g_in_ino   = -1;
    g_in_pos   = 0;
}

void k_putc(int ch) {
    if (g_out_mode == IO_CONSOLE) {
        putc(ch);
    } else if (g_out_mode == IO_TERM) {
        wm_term_putc(ch);
    } else if (g_out_mode == IO_PIPE) {
        if (g_pipe_b_len < PIPE_CAP - 1) {
            g_pipe_b[g_pipe_b_len++] = ch;
            g_pipe_b[g_pipe_b_len] = 0;
        }
    } else if (g_out_mode == IO_FILE) {
        if (g_out_ino > 0 && g_inodes[g_out_ino].slot >= 0) {
            int sz = g_inodes[g_out_ino].size;
            if (sz < MFS_DATA_CAP - 1) {
                int *buf = mfs_slot_ptr(g_inodes[g_out_ino].slot);
                buf[sz] = ch;
                buf[sz + 1] = 0;
                g_inodes[g_out_ino].size = sz + 1;
            }
        }
    }
}

int k_getc_in(void) {
    if (g_in_mode == IO_CONSOLE) return getc();
    if (g_in_mode == IO_PIPE) {
        if (g_in_pos < g_pipe_a_len) return g_pipe_a[g_in_pos++];
        return -1;
    }
    if (g_in_mode == IO_FILE) {
        if (g_in_ino > 0 && g_inodes[g_in_ino].slot >= 0) {
            if (g_in_pos < g_inodes[g_in_ino].size) {
                int *buf = mfs_slot_ptr(g_inodes[g_in_ino].slot);
                return buf[g_in_pos++];
            }
        }
        return -1;
    }
    return -1;
}

void k_puts(const char *s) {
    int i = 0;
    while (s[i]) { k_putc(s[i]); i++; }
}

void k_putint(int n) {
    if (n == 0) { k_putc('0'); return; }
    if (n < 0) { k_putc('-'); n = -n; }
    char buf[24];
    int i = 0;
    while (n > 0) { buf[i++] = '0' + (n % 10); n = n / 10; }
    while (i > 0) k_putc(buf[--i]);
}

void k_readline_console(char *buf, int maxn) {
    int n = 0;
    while (1) {
        int c = getc();
        if (c < 0 || c == '\n' || c == '\r') break;
        if (c == 8 || c == 127) { if (n > 0) n--; }
        else if (n < maxn - 1) buf[n++] = c;
    }
    buf[n] = 0;
}
