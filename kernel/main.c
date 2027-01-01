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
#include "vmm.h"
#include "res.h"
#include "fs.h"
#include "io.h"
#include "proc.h"
#include "syscall.h"
#include "net.h"
#include "../drivers/smp.h"

void kernel_init_shell(void) {
    g_mex2_depth = 0;
    ksys_reset_stdio();
    int sh_ino = mfs_resolve(0, "/sbin/init");
    if (sh_ino <= 0 || g_inodes[sh_ino].type != FT_BIN) {
        k_puts("init: /sbin/init not found\n");
        smp_shutdown_all();
        halt();
        return;
    }
    char *av[2];
    av[0] = "/sbin/init";
    av[1] = (char *)0;
    int rc = 0;
    mexe_exec_argv(sh_ino, 1, av, &rc);
    smp_shutdown_all();
    k_puts("MAYNIX halted.\n");
    halt();
}

int main(void) {
    if (hw_core_id() != 0) {
        smp_ap_main();
        halt();
        return 0;
    }

    vmm_init();
    res_init();
    vmm_map_discovered();
    vmm_init_shram();
    io_reset();
    ksys_init();
    net_init();
    mfs_init_root();
    proc_init();
    drv_smp_boot_all();

    kernel_init_shell();
    return 0;
}
