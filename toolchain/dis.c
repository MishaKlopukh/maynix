/* ============================================================================
 * MAYNIX Standalone Native Disassembler (/bin/dis, toolchain/dis.c)
 *   Pure userspace tool using ONLY `include/libc/*` syscalls!
 *   Decodes MEXE64, MEXE32, MEX2, and MXR2 native instructions.
 * ============================================================================ */

#include "../include/maynix/exec.h"
#include "../include/libc/stdio.h"
#include "../include/libc/unistd.h"

static void dis_puthex(int v) {
    char hex[16];
    int n = 0;
    u_puts("0x");
    if (v == 0) { u_putc('0'); return; }
    while (v != 0 && n < 16) {
        int d = v & 15;
        hex[n++] = (d < 10) ? ('0' + d) : ('a' + d - 10);
        v = (v >> 4) & 0x0FFFFFFF;
    }
    while (n > 0) u_putc(hex[--n]);
}

int main(void) {
    if (u_argc() < 2) { u_puts("usage: dis <bin>\n"); return 1; }
    const char *path = u_argv(1);
    int fd = open(path, O_RDONLY);
    if (fd < 0) { u_puts("dis: not a MEXE binary\n"); return 1; }
    int img[36];
    int rd = read(fd, (char *)img, 36);
    close(fd);
    if (rd < MEXE_HDR_WORDS ||
        (img[0] != MEXE_MAGIC && img[0] != MEXE_MAGIC_SH && img[0] != MEXE_MAGIC_RES)) {
        u_puts("dis: bad magic\n");
        return 1;
    }
    int arch = img[1];
    int entry = img[2];
    int nwords = img[3];
    int off = MEXE_HDR_WORDS;
    if (img[0] == MEXE_MAGIC_RES && rd >= MEXE_RES_HDR_WORDS) {
        off = img[4];
        if (off >= rd) off = MEXE_HDR_WORDS;
    }
    u_puts("MEXE"); u_putint(arch);
    u_puts(" entry=+"); u_putint(entry);
    u_puts(" words="); u_putint(nwords); u_putc('\n');

    int lim = rd - off;
    if (nwords < lim) lim = nwords;
    if (lim > 20) lim = 20;
    int i = 0;
    while (i < lim) {
        int w = img[off + i];
        u_puts("  +"); u_putint(i); u_puts(": ");
        int swi = (arch == 64) ? ((w >> 63) & 1) : ((w >> 31) & 1);
        int drs = (arch == 64) ? ((w >> 60) & 7) : ((w >> 28) & 7);
        int srs = (arch == 64) ? ((w >> 57) & 7) : ((w >> 25) & 7);
        int lit = (arch == 64) ? ((w >> 56) & 1) : ((w >> 24) & 1);
        if (swi) {
            int dst = (arch == 64) ? ((w >> 32) & 0xFFFFFF) : ((w >> 12) & 0xFFF);
            int src = (arch == 64) ? (w & 0xFFFFFFFF) : (w & 0xFFF);
            u_puts(lit ? "SWI #" : "SWI ");
            if (srs) { u_puts("R"); u_putint((~srs) & 7); u_putc('+'); }
            u_putint(src); u_puts(" ~> ");
            if (drs) { u_puts("R"); u_putint((~drs) & 7); u_putc('+'); }
            u_putint(dst); u_putc('\n');
            i++;
        } else {
            int dst = w & 0xFFFFFF;
            int src = (i + 1 < lim) ? img[off + i + 1] : 0;
            u_puts(lit ? "DWI #" : "DWI ");
            dis_puthex(src); u_puts(" ~> ");
            dis_puthex(dst); u_putc('\n');
            i += 2;
        }
    }
    return 0;
}
