#include "dis.h"
#include "../include/maynix/exec.h"
#include "../kernel/fs.h"
#include "../kernel/io.h"

/* ============================================================================
 * MAYNIX On-Chip Native Disassembler (`dis <mexe_bin>`)
 *   Decodes MEXE64 and MEXE32 native instructions from MFS into readable form.
 * ============================================================================ */

static void dis_puthex(int v) {
    char hex[16];
    int n = 0;
    k_puts("0x");
    if (v == 0) { k_putc('0'); return; }
    while (v != 0 && n < 16) {
        int d = v & 15;
        hex[n++] = (d < 10) ? ('0' + d) : ('a' + d - 10);
        v = (v >> 4) & 0x0FFFFFFF;
    }
    while (n > 0) k_putc(hex[--n]);
}

int cmd_dis(const char *path) {
    int ino = mfs_resolve(g_cwd, path);
    if (ino <= 0 || g_inodes[ino].type != FT_BIN || g_inodes[ino].entry_fn != 0) {
        k_puts("dis: not a MEXE binary\n");
        return 1;
    }
    int img[28];
    int rd = mfs_read_at(ino, 0, img, 28);
    if (rd < MEXE_HDR_WORDS || (img[0] != MEXE_MAGIC && img[0] != MEXE_MAGIC_SH)) { k_puts("dis: bad magic\n"); return 1; }
    int arch = img[1];
    int entry = img[2];
    int nwords = img[3];
    k_puts("MEXE"); k_putint(arch);
    k_puts(" entry=+"); k_putint(entry);
    k_puts(" words="); k_putint(nwords); k_putc('\n');

    int lim = (nwords < 20) ? nwords : 20;
    int i = 0;
    while (i < lim) {
        int w = img[MEXE_HDR_WORDS + i];
        k_puts("  +"); k_putint(i); k_puts(": ");
        int swi = (arch == 64) ? ((w >> 63) & 1) : ((w >> 31) & 1);
        int drs = (arch == 64) ? ((w >> 60) & 7) : ((w >> 28) & 7);
        int srs = (arch == 64) ? ((w >> 57) & 7) : ((w >> 25) & 7);
        int lit = (arch == 64) ? ((w >> 56) & 1) : ((w >> 24) & 1);
        if (swi) {
            int dst = (arch == 64) ? ((w >> 32) & 0xFFFFFF) : ((w >> 12) & 0xFFF);
            int src = (arch == 64) ? (w & 0xFFFFFFFF) : (w & 0xFFF);
            k_puts(lit ? "SWI #" : "SWI ");
            if (srs) { k_puts("R"); k_putint((~srs) & 7); k_putc('+'); }
            k_putint(src); k_puts(" ~> ");
            if (drs) { k_puts("R"); k_putint((~drs) & 7); k_putc('+'); }
            k_putint(dst); k_putc('\n');
            i++;
        } else {
            int dst = (arch == 64) ? (w & 0xFFFFFF) : (w & 0xFFFFFF);
            int src = (i + 1 < nwords) ? img[MEXE_HDR_WORDS + i + 1] : 0;
            k_puts(lit ? "DWI #" : "DWI ");
            dis_puthex(src); k_puts(" ~> ");
            dis_puthex(dst); k_putc('\n');
            i += 2;
        }
    }
    return 0;
}
