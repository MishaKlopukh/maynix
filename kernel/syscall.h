#ifndef MAYNIX_KERNEL_SYSCALL_H
#define MAYNIX_KERNEL_SYSCALL_H

#include "../include/maynix/hw.h"
#include "../include/maynix/syscall.h"
#include "../include/maynix/exec.h"
#include "vmm.h"
#include "io.h"
#include "proc.h"
#include "../drivers/math_hw.h"

/* ============================================================================
 * MAYNIX Kernel Syscall Dispatcher & Fixed-Address MEXE Loader
 *   - All MEXE binaries are linked for g_exec_buf[512] in LRAM, so they run
 *     at full 1-cycle LRAM speed and are slot-independent across reboots!
 *   - Exposes POSIX I/O, process, hardware math, and MAYN32 memory-bank
 *     provisioning syscalls through SHRAM[0x0011].
 * ============================================================================ */

int g_exec_buf[MFS_DATA_CAP];

static int ksys_dispatch(int num, int a0, int a1, int a2) {
    if (num == SYS_PUTC)       { k_putc(a0); return 0; }
    if (num == SYS_PUTINT)     { k_putint(a0); return 0; }
    if (num == SYS_PUTS)       { k_puts((char *)a0); return 0; }
    if (num == SYS_GETC)       { return k_getc_in(); }
    if (num == SYS_WRITE) {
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
    if (num == SYS_GETPID)     { return g_cur_pid; }
    if (num == SYS_TICKS)      { return hw_cycles(); }
    if (num == SYS_SYNC)       { return mfs_sync(); }
    if (num == SYS_UNLINK)     { return mfs_unlink(g_cwd, (const char *)a0); }
    if (num == SYS_MKDIR)      { return mfs_mkdir(g_cwd, (const char *)a0); }
    if (num == SYS_BANK_ALLOC) { return vmm_bank_alloc(g_cur_pid + 1); }
    if (num == SYS_BANK_FREE)  { return vmm_bank_free(a0); }
    if (num == SYS_BANK_MAP)   { return vmm_map_user_bank(a0, a1); }
    if (num == SYS_SDIV)       { return drv_sdiv(a0, a1); }
    if (num == SYS_SMOD)       { return drv_smod(a0, a1); }
    return -1;
}

static void ksys_init(void) {
    vmm_map_win(SHRAM_WIN, TILE_SHRAM, 0);
    poke(MAYNIX_ABI_MAGIC_ADDR, MAYNIX_ABI_MAGIC);
    poke(MAYNIX_ABI_SYS_ADDR, fn_addr(ksys_dispatch));
    poke(MAYNIX_ABI_ARCH_ADDR, hw_is_64bit() ? 64 : 32);
}

/* Load a MEXE binary from banked MFS into LRAM g_exec_buf[] and execute it! */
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
    int nwords    = img[3];
    if (nwords <= 0 || nwords > MEXE_MAX_WORDS) {
        k_puts("exec: bad MEXE size\n");
        return -1;
    }
    int i;
    for (i = 0; i < nwords; i++) g_exec_buf[i] = img[MEXE_HDR_WORDS + i];
    int entry_addr = (int)(g_exec_buf + entry_off);
    int rc = call_addr(entry_addr);
    if (out_rc) *out_rc = rc;
    return 0;
}

#endif
