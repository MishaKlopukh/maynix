#include "../include/libc/stdio.h"
#include "../include/libc/unistd.h"
#include "../include/libc/string.h"
#include "../include/libc/net.h"
int main(void) {
    char bytes[33], b[8];
    int p[2], a, c, failed = 0;
    int no_rng = u_argc() > 1 && !strcmp(u_argv(1), "no-rng");
    int n = getrandom(bytes, 33);
    if ((no_rng && n != -1) || (!no_rng && n != 33) || getrandom(bytes, -1) != -1 || getrandom(bytes, 4097) != -1) failed++;
    else u_puts("remotecheck: RNG availability and bounds OK\n");
    if (m_sock_avail(-1) != -2 || m_sock_avail(1) != -2) failed++;
    a = m_socket(SOCK_STREAM); c = m_socket(SOCK_STREAM);
    if (a < 0 || c < 0 || m_bind(a, 19023) || m_bind(c, 19023) != -1 || m_listen(a) || m_sock_avail(a) != 0 || m_sock_cloexec(a)) failed++;
    else u_puts("remotecheck: socket polling, bind collision, CLOEXEC OK\n");
    if (a >= 0) close(a);
    if (c >= 0) close(c);
    if (openpty(p) < 0) failed++;
    else {
        if (write(p[0], "abc", 3) != 3 || pty_eof(p[0]) || read(p[1], b, 8) != 3 || memcmp(b, "abc", 3) || read(p[1], b, 8) != 0 || write(p[0], "x", 1) != -1) failed++;
        else u_puts("remotecheck: PTY input EOF preserves buffered bytes OK\n");
        close(p[0]); close(p[1]);
    }
    if (failed) { u_printf("remotecheck: %d FAILED\n", failed); return 1; }
    u_puts("remotecheck: ALL PASS\n"); return 0;
}
