#ifndef MAYNIX_IO_H
#define MAYNIX_IO_H

#include "fs.h"

/* ============================================================================
 * MAYNIX Unified I/O, File Descriptors, Redirection, and Pipe Buffers
 *   stdout (FD 1) can target:
 *     IO_CONSOLE (0) : live MMIO_OUT
 *     IO_PIPE    (1) : g_pipe_out[] buffer (for `cmd1 | cmd2`)
 *     IO_FILE    (2) : MFS inode (for `cmd > file` / `cmd >> file`)
 *     IO_NULL    (3) : /dev/null
 *   stdin (FD 0) can target:
 *     IO_CONSOLE (0) : live MMIO_IN
 *     IO_PIPE    (1) : g_pipe_in[] buffer (for `cmd1 | cmd2`)
 *     IO_FILE    (2) : MFS inode (for `cmd < file`)
 * ============================================================================ */

#define IO_CONSOLE 0
#define IO_PIPE    1
#define IO_FILE    2
#define IO_NULL    3

#define PIPE_CAP   512

int  g_out_mode;
int  g_out_ino;
int  g_in_mode;
int  g_in_ino;
int  g_in_pos;

char g_pipe_a[PIPE_CAP];
int  g_pipe_a_len;
char g_pipe_b[PIPE_CAP];
int  g_pipe_b_len;

static void io_reset(void) {
    g_out_mode = IO_CONSOLE;
    g_out_ino  = -1;
    g_in_mode  = IO_CONSOLE;
    g_in_ino   = -1;
    g_in_pos   = 0;
}

static void k_putc(int ch) {
    if (g_out_mode == IO_CONSOLE) {
        putc(ch);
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

static int k_getc_in(void) {
    if (g_in_mode == IO_CONSOLE) {
        return getc();
    } else if (g_in_mode == IO_PIPE) {
        if (g_in_pos < g_pipe_a_len) return g_pipe_a[g_in_pos++];
        return -1;
    } else if (g_in_mode == IO_FILE) {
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

static void k_puts(const char *s) {
    int i = 0;
    while (s[i]) {
        k_putc(s[i]);
        i++;
    }
}

static void k_putint(int n) {
    if (n == 0) { k_putc('0'); return; }
    if (n < 0) { k_putc('-'); n = -n; }
    char buf[24];
    int i = 0;
    while (n > 0) {
        buf[i++] = '0' + (n % 10);
        n = n / 10;
    }
    while (i > 0) k_putc(buf[--i]);
}

static void k_readline_console(char *buf, int maxn) {
    int n = 0;
    while (1) {
        int c = getc();
        if (c < 0 || c == '\n' || c == '\r') break;
        if (c == 8 || c == 127) {
            if (n > 0) n--;
        } else if (n < maxn - 1) {
            buf[n++] = c;
        }
    }
    buf[n] = 0;
}

#endif
