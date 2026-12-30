/* Disk-resident system supervisor. The kernel reserves PID 0 for init. */
#include "../include/libc/stdio.h"
#include "../include/libc/unistd.h"

static int start_shell(char *arg) {
    char *av[3];
    av[0] = "/bin/sh";
    av[1] = arg;
    av[2] = (char *)0;
    return spawn(av[0], av, SPAWN_PREEMPT | SPAWN_NOWAIT | SPAWN_CORE0);
}

int main(void) {
    if (getpid() != 0) {
        u_puts("init: must be started by the kernel\n");
        return 1;
    }
    int status;
    int rc_pid = start_shell("/etc/rc");
    if (rc_pid < 0) u_puts("init: cannot start /etc/rc\n");
    else {
        int pid;
        do { pid = waitpid(rc_pid, &status, 0); } while (pid == -4);
        if (pid == rc_pid) u_puts("init: /etc/rc completed\n");
    }
    for (;;) {
        int shell = start_shell("-i");
        if (shell < 0) {
            u_puts("init: cannot start console shell\n");
            usleep(1000000);
            continue;
        }
        for (;;) {
            int pid = waitpid(-1, &status, 0);
            if (pid == shell || pid == -10) break;
            if (pid < 0 && pid != -4) usleep(100000);
        }
        usleep(100000);
    }
    return 0;
}
