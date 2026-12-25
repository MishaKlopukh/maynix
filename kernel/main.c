/*
 * MAYNIX Kernel Entry Point (maynix/kernel/main.c)
 *   Unix-like operating system with self-hosting native toolchain (cc, as),
 *   hierarchical MFS filesystem + block disk persistence, pipes/redirection,
 *   MEXE native executable loader, kernel syscall ABI, and hardware-timer
 *   preemptive multitasking.
 */

#include "../include/maynix/hw.h"
#include "../include/maynix/syscall.h"
#include "../include/maynix/exec.h"
#include "../include/libc/string.h"
#include "kmem.h"
#include "fs.h"
#include "io.h"
#include "proc.h"
#include "syscall.h"
#include "../toolchain/cc.h"
#include "../toolchain/as.h"
#include "../user/coreutils.h"
#include "../user/sh.h"

int main(void) {
    /* Map core hardware windows */
    mux_map(SHRAM_WIN, TILE_SHRAM, 0);
    mux_map(MBOX0_WIN, TILE_MBOX0, 0);
    mux_map(BLK_WIN,   TILE_BLK,   0);

    kmem_init();
    io_reset();
    ksys_init();
    mfs_init_root();
    proc_init();

    /* Print /etc/motd on boot */
    cmd_cat("/etc/motd");

    /* Launch Unix shell (init -> sh) */
    sh_main();
    halt();
    return 0;
}
