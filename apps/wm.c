/* ============================================================================
 * MAYNIX Standalone Pure Window Manager Launcher (`apps/wm.c` -> `/bin/wm`)
 *   Runs identically on BOTH MAYN64 and MAYN32 using `<libc/wm.h>`.
 * ============================================================================ */

#include "../include/libc/wm.h"

int main(void) {
    int interactive = 0;
    if (sys_argc() >= 2) {
        const char *a = (const char *)sys_argv(1);
        if (a && a[0] == '-' && a[1] == 'i' && a[2] == 0) interactive = 1;
    }

    wm_state_t *wm = wm_ensure_init();
    wm_draw_desktop_bg(wm, -1);
    gfx_present();

    if (!interactive) {
        puts("wm: ");
        putint(wm->w);
        putchar('x');
        putint(wm->h);
        puts(" pure WM server (run 'mde' for desktop environment)\n");
        return 0;
    }

    char *av[2];
    av[0] = "/bin/mde";
    av[1] = (char *)0;
    int pid = spawn("/bin/mde", av, 0);
    if (pid < 0) return 1;
    int st = 0;
    waitpid(pid, &st, 0);
    return (st >> 8) & 0xFF;
}
