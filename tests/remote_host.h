/* Host adapter used only for exercising the native protocol implementation
 * against OpenSSH. No host crypto or SSH library replaces the guest code. */
#ifndef MAYNIX_REMOTE_HOST_H
#define MAYNIX_REMOTE_HOST_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <signal.h>
#include <time.h>
#include <sched.h>
#include <termios.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <netinet/in.h>
#include <netdb.h>
static int host_argc;
static char **host_argv;
static int u_argc(void) { return host_argc; }
static char *u_argv(int n) { return host_argv[n]; }
#define u_puts(s) fputs((s), stdout)
#define u_printf printf
static unsigned int u_ticks(void) {
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (unsigned int)((unsigned long long)t.tv_sec * 10000000ull + t.tv_nsec / 100);
}
static int test_getrandom(char *out, int n) {
    FILE *f = fopen("/dev/urandom", "rb"); int r;
    if (!f) return -1;
    r = (int)fread(out, 1, n, f); fclose(f); return r;
}
#define getrandom test_getrandom
static int m_sock_avail(int fd) {
    int n = 0; char b;
    if (ioctl(fd, FIONREAD, &n) < 0) return -2;
    if (n) return n;
    n = (int)recv(fd, &b, 1, MSG_PEEK | MSG_DONTWAIT);
    return n == 0 ? -1 : n < 0 && errno != EAGAIN && errno != EWOULDBLOCK ? -2 : 0;
}
static int m_socket(int type) { return socket(AF_INET, type, 0); }
static int m_sock_cloexec(int fd) { return fcntl(fd, F_SETFD, FD_CLOEXEC); }
static int m_connect(int fd, int ip, int port) {
    struct sockaddr_in a = {0}; a.sin_family = AF_INET; a.sin_port = htons(port); a.sin_addr.s_addr = htonl((unsigned int)ip);
    return connect(fd, (struct sockaddr *)&a, sizeof(a));
}
static int net_resolve(const char *host, int *ip) {
    struct addrinfo hints = {0}, *r; hints.ai_family = AF_INET;
    if (getaddrinfo(host, NULL, &hints, &r)) return -1;
    *ip = (int)ntohl(((struct sockaddr_in *)r->ai_addr)->sin_addr.s_addr);
    freeaddrinfo(r); return 0;
}
static int m_bind(int fd, int port) {
    struct sockaddr_in a = {0}; int yes = 1; setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    a.sin_family = AF_INET; a.sin_port = htons(port); a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    return bind(fd, (struct sockaddr *)&a, sizeof(a));
}
static int m_listen(int fd) { fcntl(fd, F_SETFL, O_NONBLOCK); return listen(fd, 4); }
static int m_accept(int fd, int *ip, int *port) { (void)ip; (void)port; return accept(fd, NULL, NULL); }
static int tty_ctl(int op, int value) {
    static struct termios saved; static int valid;
    struct termios raw; struct winsize size; struct pollfd p = {0, POLLIN, 0};
    if (op == 0) return poll(&p, 1, 0) > 0 ? 1 : 0;
    if (op == 2) { if (ioctl(0, TIOCGWINSZ, &size)) return 0; return (size.ws_row << 16) | size.ws_col; }
    if (op == 1 && value) {
        if (tcgetattr(0, &saved)) return -1; valid = 1; raw = saved; cfmakeraw(&raw); return tcsetattr(0, TCSANOW, &raw);
    }
    return valid ? tcsetattr(0, TCSANOW, &saved) : 0;
}
static int remote_write(int fd, const char *s, int n) {
    int done = 0;
    while (done < n) { int r = (int)write(fd, s + done, n - done); if (r <= 0) return -1; done += r; }
    return 0;
}
static int remote_port(const char *s) {
    int n = 0; if (!s || !*s) return -1;
    while (*s) { if (*s < '0' || *s > '9') return -1; n = n * 10 + *s++ - '0'; if (n > 65535) return -1; }
    return n > 0 ? n : -1;
}
static int remote_shell(int *master, const char *command) {
    int pair[2], pid;
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, pair)) return -1;
    pid = fork();
    if (!pid) {
        close(pair[0]); dup2(pair[1], 0); dup2(pair[1], 1); dup2(pair[1], 2); close(pair[1]);
        execl("/bin/sh", "sh", command ? "-c" : "-i", command, (char *)NULL); _exit(127);
    }
    close(pair[1]); if (pid < 0) { close(pair[0]); return -1; } *master = pair[0]; return pid;
}
static int pty_avail(int fd) { return m_sock_avail(fd); }
static int pty_eof(int fd) { return shutdown(fd, SHUT_WR); }
static int pty_set_size(int fd, int cols, int rows) { (void)fd; (void)cols; (void)rows; return 0; }
static void remote_stop(int master, int pid) {
    int status;
    if (pid > 0 && waitpid(pid, &status, WNOHANG) == 0) { kill(pid, SIGKILL); waitpid(pid, &status, 0); }
    if (master >= 0) close(master);
}
#endif
