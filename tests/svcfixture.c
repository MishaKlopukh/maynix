/* Guest-only lifecycle fixtures; never installed in production images. */
#include "../include/libc/stdio.h"
#include "../include/libc/string.h"
#include "../include/libc/stdlib.h"
#include "../include/libc/unistd.h"
#include "../include/maynix/service.h"
#include "../include/libc/wm.h"
#include "../include/maynix/hw.h"

static volatile int busy;
static svc_message_t message;

/* Emulator input injection port, used only by this test executable. */
static void input_event(int event) {
    kstat(KSTAT_IRQ_MASK, 0, 0);
    int saved = portal_cfg_get(2);
    portal_map(2, TILE_PS2, 0);
    poke(portal_addr(2, 6), event);
    portal_cfg_set(2, saved);
    kstat(KSTAT_IRQ_UNMASK, 0, 0);
}

static void term(int sig) {
    (void)sig;
    puts("fixture: graceful TERM\n");
    exit(0);
}
int main(void) {
    char *mode = u_argc() > 1 ? u_argv(1) : "clean";
    if (!strcmp(mode, "smp-browser")) {
        char *av[4]; int status;
        av[0] = "/bin/browser"; av[1] = "-d"; av[2] = "http://10.0.2.3/"; av[3] = 0;
        int pid = spawn(av[0], av, SPAWN_PREEMPT | SPAWN_NOWAIT);
        if (pid <= 0 || waitpid(pid, &status, 0) != pid || status != 0) return 1;
        puts("fixture: SMP browser PASS\n");
        return 0;
    }
    if (!strcmp(mode, "smp-check") || !strcmp(mode, "smp-priority-check")) {
        char mark[64];
        int fd = open("/tmp/smp-placement", O_RDONLY), n;
        if (fd < 0) return 1;
        n = read(fd, mark, 63); close(fd);
        if (n <= 0) return 2;
        mark[n] = 0;
        if (!strcmp(mode, "smp-priority-check")) {
            procinfo_t info; int index;
            for (index = 0; proc_info(index, &info) == 0; index++) {
                if (info.pid == atoi(mark)) {
                    if (info.prio != 2) return 4;
                    puts("fixture: SMP priority PASS\n"); return 0;
                }
            }
            return 5;
        }
        if (kill(atoi(mark), 0) == 0) { puts("fixture: SMP orphan survived stop\n"); return 3; }
        puts("fixture: SMP orphan stop PASS\n");
        return 0;
    }
    if (!strcmp(mode, "smp-leaf")) {
        char mark[64];
        int fd = open("/tmp/smp-placement", O_WRONLY | O_CREAT | O_TRUNC);
        int n = snprintf(mark, sizeof(mark), "%d %d\n", getpid(), hw_core_id());
        if (fd < 0 || write(fd, mark, n) != n) return 1;
        close(fd);
        for (;;) usleep(10000);
    }
    if (!strcmp(mode, "smptree") || !strcmp(mode, "smp-parent")) {
        char *av[3]; av[0] = "/bin/svcfixture";
        av[1] = !strcmp(mode, "smptree") ? "smp-parent" : "smp-leaf"; av[2] = 0;
        int pid = spawn(av[0], av, SPAWN_PREEMPT | SPAWN_NOWAIT);
        if (pid <= 0) return 1;
        if (!strcmp(mode, "smp-parent")) return 0; /* leave an orphan in the same group */
    }
    if (!strcmp(mode, "crash")) return 7;
    if (!strcmp(mode, "clean")) return 0;
    if (!strcmp(mode, "wait")) { usleep(90000000); return 0; }
    if (!strcmp(mode, "short")) { usleep(10000000); return 0; }
    if (!strcmp(mode, "route")) {
        wm_state_t *wm = wm_ensure_init();
        if (!wm_desktop_active(wm) || sizeof(wm_state_t) > 4096) return 1;
        int round, key;
        for (round = 0; round < 8; round++) {
            int wid = wm_create("Input test", 220, 160);
            if (wid < 0) return 2;
            for (key = 'a'; key <= 'z'; key++) {
                input_event((1 << 24) | key);
                int start = ticks(), got = 0;
                do {
                    int ev = wm_poll_event(wid);
                    if ((ev >> 24) == WM_EV_KEY) { got = ev & 65535; break; }
                    usleep(4000);
                } while (((ticks() - start) & 0x3FFFFFFF) < 2000000);
                if (got != key) { printf("fixture: lost key %d got %d\n", key, got); return 3; }
            }
            wm_destroy(wid);
        }
        puts("fixture: desktop input routing PASS\n");
        return 0;
    }
    if (!strcmp(mode, "desktop")) {
        wm_state_t *wm = wm_ensure_init();
        int round;
        for (round = 0; round < 12; round++) {
            int x = wm_panel_start_x(wm) + 3 * 48 + 8;
            input_event((3 << 24) | (10 << 12) | x); /* CALC panel button */
            int start = ticks();
            while (wm->zcount == 0 && ((ticks() - start) & 0x3FFFFFFF) < 4000000) usleep(4000);
            if (wm->zcount == 0) { puts("fixture: launcher unresponsive\n"); return 1; }
            input_event((1 << 24) | 27); /* ESC must reach Calc, not close MDE */
            start = ticks();
            while (wm->zcount != 0 && ((ticks() - start) & 0x3FFFFFFF) < 4000000) usleep(4000);
            if (wm->zcount != 0 || !wm_desktop_active(wm)) { puts("fixture: desktop close unresponsive\n"); return 2; }
        }
        /* Keep several windows alive, then close the focused one in turn. */
        for (round = 0; round < 3; round++) {
            int x = wm_panel_start_x(wm) + 3 * 48 + 8;
            input_event((3 << 24) | (10 << 12) | x);
            int start = ticks();
            while (wm->zcount < round + 1 && ((ticks() - start) & 0x3FFFFFFF) < 4000000) usleep(4000);
            if (wm->zcount != round + 1) {
                printf("fixture: multi-open expected %d got %d\n", round + 1, wm->zcount);
                return 3;
            }
        }
        for (round = 3; round > 0; round--) {
            input_event((1 << 24) | 27);
            int start = ticks();
            while (wm->zcount >= round && ((ticks() - start) & 0x3FFFFFFF) < 4000000) usleep(4000);
            if (wm->zcount != round - 1) {
                printf("fixture: multi-close expected %d got %d focus %d\n", round - 1, wm->zcount, wm->focus_wid);
                return 4;
            }
        }
        puts("fixture: repeated desktop launch/close PASS\n");
        return 0;
    }
    if (!strcmp(mode, "input")) {
        puts("fixture: waiting for input\n");
        syscall(SYS_GFX, 13, 0, 0);
        return 0;
    }
    if (!strcmp(mode, "hog")) {
        for (;;) busy++;
    }
    if (!strcmp(mode, "denied")) {
        setuid(123);
        message.command = SVC_STATUS;
        if (syscall(SYS_SERVICE, SVC_SUBMIT, (int)&message, 0) != -1 || sys_halt() != -1) return 1;
        puts("fixture: unprivileged control denied\n");
        return 0;
    }
    if (!strcmp(mode, "rpc")) {
        int start = u_ticks(), ticket, result;
        message.command = SVC_STATUS;
        do {
            ticket = syscall(SYS_SERVICE, SVC_SUBMIT, (int)&message, 0);
            if (ticket != -16) break;
            usleep(20000);
        } while (((u_ticks() - start) & 0x3FFFFFFF) < SVC_RPC_TIMEOUT / 2);
        if (ticket < 0) return 1;
        do {
            result = syscall(SYS_SERVICE, SVC_RESULT, (int)&message, ticket);
            if (result != -11) break;
            usleep(20000);
        } while (((u_ticks() - start) & 0x3FFFFFFF) < SVC_RPC_TIMEOUT / 2);
        return result == 0 && message.result == 0 ? 0 : 1;
    }
    if (!strcmp(mode, "clients")) {
        int pids[3], i, status;
        char *av[3]; av[0] = "/bin/svcfixture"; av[1] = "rpc"; av[2] = (char *)0;
        for (i = 0; i < 3; i++) pids[i] = spawn(av[0], av, SPAWN_PREEMPT | SPAWN_NOWAIT);
        for (i = 0; i < 3; i++)
            if (pids[i] < 0 || waitpid(pids[i], &status, 0) != pids[i] || status != 0) return 1;
        puts("fixture: parallel RPC PASS\n");
        return 0;
    }
    if (!strcmp(mode, "tree") || !strcmp(mode, "orphan")) {
        char *av[3]; av[0] = "/bin/svcfixture"; av[1] = "stubborn"; av[2] = (char *)0;
        int pid = spawn(av[0], av, 0);
        printf("fixture: child %d\n", pid);
        if (!strcmp(mode, "orphan")) return 7;
    }
    if (!strcmp(mode, "graceful")) signal(15, (int)term);
    else signal(15, 1);
    puts("fixture: ready\n");
    for (;;) usleep(10000);
    return 0;
}
