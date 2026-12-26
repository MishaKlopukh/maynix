#include "io.h"
#include "syscall.h"
#include "../user/wm.h"

void io_reset(void) {
    ksys_reset_stdio();
}

void k_putc(int ch) {
    char c = ch;
    ksys_write_fd(STDOUT_FILENO, &c, 1);
}

int k_getc_in(void) {
    char c = 0;
    if (ksys_read_fd(STDIN_FILENO, &c, 1) <= 0) return -1;
    return c;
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
        if (wm_is_running()) {
            while (peek(0x32) == 0) {
                wm_poll();
            }
        }
        int c = getc();
        if (c <= 0 || c == '\n' || c == '\r') break;
        if (c == 8 || c == 127) { if (n > 0) n--; }
        else if (n < maxn - 1) buf[n++] = c;
    }
    buf[n] = 0;
}
