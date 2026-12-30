#include "remote.h"
#include "telnet_proto.h"
static telnet_t tn;

static int tn_send(int fd, const char *buf, int n) {
    char out[768];
    int i, k = 0;
    for (i = 0; i < n; i++) k += tn_encode(&tn, buf[i], out + k);
    return remote_write(fd, out, k);
}
static int tn_size(int fd) {
    char b[16], v[4];
    int size = tty_ctl(2, 0), n = 0, i, c;
    if (size <= 0) size = (24 << 16) | 80;
    v[0] = (size >> 8) & 255; v[1] = size & 255;
    v[2] = (size >> 24) & 255; v[3] = (size >> 16) & 255;
    b[n++] = (char)TN_IAC; b[n++] = (char)250; b[n++] = TN_NAWS;
    for (i = 0; i < 4; i++) { c = v[i] & 255; b[n++] = c; if (c == TN_IAC) b[n++] = c; }
    b[n++] = (char)TN_IAC; b[n++] = (char)240;
    return remote_write(fd, b, n);
}
static int tn_receive(int fd, int dest, int master) {
    char in[256], out[256];
    int n = m_sock_avail(fd), i, k = 0;
    if (n < 0) return -1;
    if (n == 0) return 0;
    if (n > 256) n = 256;
    n = read(fd, in, n);
    if (n <= 0) return -1;
    for (i = 0; i < n; i++) {
        int c = tn_feed(&tn, in[i]);
        if (tn.nr) {
            if (remote_write(fd, tn.reply, tn.nr) < 0) return -1;
            tn.nr = 0;
        }
        if (tn.resized) {
            tn.resized = 0;
            if (tn.server) pty_set_size(master, tn.cols, tn.rows);
            else if (tn_size(fd) < 0) return -1;
        }
        if (c >= 0) out[k++] = c;
    }
    if (k && remote_write(dest, out, k) < 0) return -1;
    return n;
}

#ifdef CMD_TELNETD
int main(void) {
    int i, port = 23, once = 0, unsafe = 0, listener, fd;
    for (i = 1; i < u_argc(); i++) {
        const char *a = u_argv(i);
        if (!strcmp(a, "-p") && i + 1 < u_argc()) port = remote_port(u_argv(++i));
        else if (!strcmp(a, "-1")) once = 1;
        else if (!strcmp(a, "-U")) unsafe = 1;
        else { port = -1; break; }
    }
    if (port < 0 || !unsafe) {
        u_puts("usage: telnetd -U [-1] [-p port]\n-U explicitly enables an unauthenticated plaintext shell.\n");
        return 1;
    }
    listener = m_socket(SOCK_STREAM);
    if (listener < 0) return 1;
    m_sock_cloexec(listener);
    if (m_bind(listener, port) < 0 || m_listen(listener) < 0) {
        u_puts("telnetd: listen failed\n"); close(listener); return 1;
    }
    u_printf("telnetd: listening on %d (unauthenticated)\n", port);
    do {
        int master, pid, status = 0, done = 0;
        char buf[256];
        fd = -1;
        while (fd < 0) {
            fd = m_accept(listener, (int *)0, (int *)0);
            if (fd < 0) sched_yield();
        }
        m_sock_cloexec(fd);
        tn_init(&tn, 1);
        tn_reply(&tn, TN_WILL, TN_ECHO); tn.local[TN_ECHO] = 1;
        tn_reply(&tn, TN_WILL, TN_SGA); tn.local[TN_SGA] = 1;
        tn_reply(&tn, TN_DO, TN_NAWS);
        if (remote_write(fd, tn.reply, tn.nr) < 0) { close(fd); break; }
        tn.nr = 0;
        tn_send(fd, "MAYNIX remote terminal\n", 22);
        pid = remote_shell(&master, (const char *)0);
        if (pid < 0) { tn_send(fd, "telnetd: shell unavailable\n", 26); close(fd); break; }
        while (!done) {
            int n = pty_avail(master);
            if (n > 0) {
                if (n > 256) n = 256;
                n = read(master, buf, n);
                if (n > 0 && tn_send(fd, buf, n) < 0) break;
            }
            if (tn_receive(fd, master, master) < 0) break;
            if (waitpid(pid, &status, WNOHANG) > 0) done = 1;
            sched_yield();
        }
        /* Drain output already queued when the child exits. */
        while (pty_avail(master) > 0) {
            int n = read(master, buf, 256);
            if (n <= 0 || tn_send(fd, buf, n) < 0) break;
        }
        remote_stop(master, done ? -1 : pid);
        close(fd);
    } while (!once);
    close(listener);
    return 0;
}
#else
int main(void) {
    int fd, ip, port = 23, rc = 0, raw = 0;
    char c;
    if (u_argc() < 2 || u_argc() > 3) {
        u_puts("usage: telnet host [port]\nCtrl-] disconnects.\n"); return 1;
    }
    if (u_argc() == 3) port = remote_port(u_argv(2));
    if (port < 0 || net_resolve(u_argv(1), &ip) < 0) {
        u_puts("telnet: invalid host or port\n"); return 1;
    }
    fd = m_socket(SOCK_STREAM);
    if (fd < 0) return 1;
    if (m_connect(fd, ip, port) < 0) {
        u_puts("telnet: connect failed\n"); close(fd); return 1;
    }
    tn_init(&tn, 0);
    u_puts("Connected. Ctrl-] disconnects.\n");
    if (isatty(0)) { tty_ctl(1, 1); raw = 1; }
    while (1) {
        if (tn_receive(fd, 1, -1) < 0) break;
        if (!raw || (tty_ctl(0, 0) & 1)) {
            int n = read(0, &c, 1);
            if (n <= 0) break;
            if ((c & 255) == 29) break;
            if (raw && tn.remote[TN_ECHO] != 1) write(1, &c, 1);
            if (tn_send(fd, &c, 1) < 0) { rc = 1; break; }
        }
        sched_yield();
    }
    if (raw) tty_ctl(1, 0);
    close(fd);
    return rc;
}
#endif
