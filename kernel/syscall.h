#ifndef MAYNIX_KERNEL_SYSCALL_H
#define MAYNIX_KERNEL_SYSCALL_H

#include "../include/maynix/hw.h"
#include "../include/maynix/syscall.h"
#include "../include/maynix/exec.h"
#include "io.h"
#include "proc.h"

/* ============================================================================
 * MAYNIX Kernel Syscall Dispatcher & MEXE Binary Loader
 *   Compiled MEXE user programs invoke kernel syscalls via the fixed ABI table
 *   at SHRAM[0x0010..0x0012] (MAYNIX_ABI_SYS_ADDR = fn_addr(ksys_dispatch)).
 * ============================================================================ */

static int ksys_dispatch(int num, int a0, int a1, int a2) {
    if (num == SYS_PUTC) {
        k_putc(a0);
        return 0;
    }
    if (num == SYS_PUTINT) {
        k_putint(a0);
        return 0;
    }
    if (num == SYS_PUTS) {
        char *s = (char *)a0;
        k_puts(s);
        return 0;
    }
    if (num == SYS_GETC) {
        return k_getc_in();
    }
    if (num == SYS_WRITE) {
        /* write(fd, buf, len) */
        char *buf = (char *)a1;
        int i;
        for (i = 0; i < a2; i++) k_putc(buf[i]);
        return a2;
    }
    if (num == SYS_READ) {
        char *buf = (char *)a1;
        int i;
        for (i = 0; i < a2; i++) {
            int c = k_getc_in();
            if (c < 0) break;
            buf[i] = c;
        }
        return i;
    }
    if (num == SYS_GETPID) {
        return g_cur_pid;
    }
    if (num == SYS_TICKS) {
        return hw_cycles();
    }
    if (num == SYS_SYNC) {
        return mfs_sync();
    }
    if (num == SYS_UNLINK) {
        return mfs_unlink(g_cwd, (const char *)a0);
    }
    if (num == SYS_MKDIR) {
        return mfs_mkdir(g_cwd, (const char *)a0);
    }
    return -1;
}

static void ksys_init(void) {
    mux_map(SHRAM_WIN, TILE_SHRAM, 0);
    poke(MAYNIX_ABI_MAGIC_ADDR, MAYNIX_ABI_MAGIC);
    poke(MAYNIX_ABI_SYS_ADDR, fn_addr(ksys_dispatch));
    poke(MAYNIX_ABI_ARCH_ADDR, hw_is_64bit() ? 64 : 32);
}

/* Execute a native MEXE binary stored in MFS inode `ino` */
static int mexe_exec(int ino, int *out_rc) {
    if (ino <= 0 || !g_inodes[ino].used || g_inodes[ino].type != FT_BIN || g_inodes[ino].slot < 0) {
        return -1;
    }
    int *img = mfs_slot_ptr(g_inodes[ino].slot);
    if (g_inodes[ino].size < MEXE_HDR_WORDS || img[0] != MEXE_MAGIC) {
        k_puts("exec: bad MEXE magic\n");
        return -1;
    }
    int want_arch = hw_is_64bit() ? 64 : 32;
    if (img[1] != want_arch) {
        k_puts("exec: wrong architecture\n");
        return -1;
    }
    int entry_off = img[2];
    int entry_addr = (int)(img + MEXE_HDR_WORDS + entry_off);
    int rc = call_addr(entry_addr);
    if (out_rc) *out_rc = rc;
    return 0;
}

#endif
