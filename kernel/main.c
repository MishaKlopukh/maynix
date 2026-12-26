/*
 * MAYNIX 1.0 Symmetric Multiprocessing (SMP) Kernel Entry Point (kernel/main.c)
 *   Compiled separately (`maynix_cc -c` -> `maynix_as -c`) and linked with
 *   crt0, libc, kernel, drivers, toolchain, and userland .mo objects via maynix_ld!
 *
 *   - Core 0 (BSP): initializes VMM, MFS2, syscall ABI, boots Cores 1..N-1
 *     with this exact same kernel image, installs /bin/*, and launches sh.
 *   - Cores 1..N-1 (APs): enter the real SMP kernel scheduler (`smp_ap_main`).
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
    if (hw_core_id() != 0) {
        smp_ap_main();
        halt();
        return 0;
    }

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
    smp_shutdown_all();
    halt();
    return 0;
}
