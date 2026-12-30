/* Shared remote-terminal helpers. */
#ifndef MAYNIX_REMOTE_H
#define MAYNIX_REMOTE_H
#include "../include/libc/stdio.h"
#include "../include/libc/string.h"
#include "../include/libc/stdlib.h"
#include "../include/libc/net.h"
#include "../include/libc/signal.h"

static int remote_write(int fd, const char *s, int n) {
    int done = 0;
    while (done < n) {
        int r = write(fd, s + done, n - done);
        if (r <= 0) return -1;
        done += r;
    }
    return 0;
}
static int remote_port(const char *s) {
    int n = 0;
    if (!s || !*s) return -1;
    while (*s) {
        if (*s < '0' || *s > '9') return -1;
        n = n * 10 + *s++ - '0';
        if (n > 65535) return -1;
    }
    return n > 0 ? n : -1;
}
/* Run child with a PTY, restoring the daemon's descriptors before return. */
static int remote_shell(int *master, const char *command) {
    int p[2], save[3], i, pid;
    char *av[4];
    *master = -1;
    for (i = 0; i < 3; i++) {
        save[i] = dup(i);
        if (save[i] < 0) {
            while (--i >= 0) close(save[i]);
            return -1;
        }
    }
    if (openpty(p) < 0) { for (i = 0; i < 3; i++) close(save[i]); return -1; }
    av[0] = "/bin/sh";
    av[1] = command ? "-c" : "-i";
    av[2] = (char *)command;
    av[3] = (char *)0;
    for (i = 0; i < 3; i++) dup2(p[1], i);
    close(p[1]);
    /* openpty marks the master close-on-spawn. Network descriptors are
     * explicitly marked with m_sock_cloexec by the remote daemons. */
    pid = spawn(av[0], av, SPAWN_PREEMPT | SPAWN_NOWAIT);
    for (i = 0; i < 3; i++) { dup2(save[i], i); close(save[i]); }
    if (pid < 0) { close(p[0]); return -1; }
    *master = p[0];
    return pid;
}
static void remote_stop(int master, int pid) {
    int st;
    if (pid > 0) {
        if (waitpid(pid, &st, WNOHANG) == 0) {
            kill(pid, SIGKILL);
            waitpid(pid, &st, 0);
        }
    }
    if (master >= 0) close(master);
}
#endif
