/*
 * MAYNIX 1.0 Kernel Entry Point (maynix/kernel/main.c)
 *   Compiled separately (`maynix_cc -c` -> `maynix_as -c`) and linked with
 *   crt0, libc, kernel, drivers, toolchain, and userland .mo objects via maynix_ld!
 */

#include "../include/maynix/hw.h"
#include "kmem.h"
#include "vmm.h"
#include "res.h"
#include "fs.h"
#include "io.h"
#include "proc.h"
#include "syscall.h"
#include "../drivers/smp.h"
#include "../user/coreutils.h"
#include "../user/sh.h"

int main(void) {
    vmm_init();
    res_init();
    kmem_init();
    io_reset();
    ksys_init();
    drv_smp_boot_all();
    mfs_init_root();
    user_install_bins();
    proc_init();

    cmd_cat("/etc/motd");
    sh_main();
    /* Signal any resident toolchain worker daemons to halt cleanly */
    vmm_map_win(SHRAM_WIN, TILE_SHRAM, 0);
    poke(SHRAM_BASE + 0x8000, 0xDEAD);
    halt();
    return 0;
}
