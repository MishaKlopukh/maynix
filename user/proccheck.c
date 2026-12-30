#include "../include/libc/stdio.h"
#include "../include/libc/unistd.h"
#include "../include/libc/wait.h"

int main(void) {
    char *av[2] = { "/bin/orphancheck", (char *)0 };
    int child = spawn(av[0], av, SPAWN_PREEMPT | SPAWN_NOWAIT);
    if (child < 0) {
        u_puts("proccheck: orphan spawn failed "); u_putint(child); u_putc('\n'); return 3;
    }
    int got = waitpid(getpid(), (int *)0, WNOHANG);
    if (got != -10) {
        u_puts("proccheck: wait on non-child returned "); u_putint(got); u_putc('\n'); return 1;
    }
    u_puts("non-child wait rejected\n");
    return 0;
}
