/*
 * MAYNIX 1.0 Kernel Entry Point (maynix/kernel/main.c)
 *   - Booted via Stage-1 ROM -> Stage-2 Hardware-Probing Bootloader (or direct)
 *   - Banked Muxer VMM (8 windows, 16x4Kw banks) + SHRAM-backed MFS2
 *   - Hardware Drivers (BLK, DMA, DIV, FPU, FB, PS2, SMP/CoreCtrl)
 *   - Self-Hosting Optimizing C Compiler (cc -O2), 2-pass Assembler (as), Disassembler (dis)
 *   - Hardware-Timer Preemptive Multitasking + Unix Shell (sh)
 */

#include "../include/maynix/hw.h"
#include "../include/maynix/syscall.h"
#include "../include/maynix/exec.h"
#include "../include/libc/string.h"
#include "kmem.h"
#include "vmm.h"
#include "res.h"
#include "fs.h"
#include "io.h"
#include "proc.h"
#include "syscall.h"
#include "../drivers/dma.h"
#include "../drivers/math_hw.h"
#include "../drivers/fb.h"
#include "../drivers/smp.h"
#include "../toolchain/cc.h"
#include "../toolchain/as.h"
#include "../toolchain/dis.h"
#include "../user/coreutils.h"
#include "../user/sh.h"

int main(void) {
    vmm_init();
    res_init();
    kmem_init();
    io_reset();
    ksys_init();
    mfs_init_root();
    proc_init();

    cmd_cat("/etc/motd");
    sh_main();
    halt();
    return 0;
}
