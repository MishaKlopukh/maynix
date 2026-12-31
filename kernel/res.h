#ifndef MAYNIX_RES_H
#define MAYNIX_RES_H

#include "../include/maynix/hw.h"
#include "../include/maynix/hwinfo.h"
#include "../include/maynix/exec.h"
#include "vmm.h"

#define MXBI_MAGIC     0x4D584249 /* "MXBI" */
#define RES_NUM_TILES  8
#define RES_MAX_UNITS  8
#define RES_MAX_DESCRIPTORS 64

/* SHRAM Bank 0 Hardware Resource Pool Table (0x10A00..0x10AFF)
 * Layout:
 *   +0..+7   : DIV[0..7]  owner PID (0=free)
 *   +8..+15  : FPU[0..7]  owner PID (0=free)
 *   +16..+23 : XALU[0..7] owner PID (0=free)
 *   +24..+31 : DMA[0..7]  owner PID (0=free)
 *   +32..+95 : Manifest descriptor leases (RES_MAX_DESCRIPTORS=64)
 *   +128..+135: BITOP[0..7] owner PID (0=free)
 */
#define RES_POOL_BASE  (SHRAM_BASE + 0x0A00)
#define RES_POOL_DMA   (RES_POOL_BASE + 24)
#define RES_POOL_BITOP (RES_POOL_BASE + 128)
#define RES_POOL_WORDS 136

/* Bank 0 fine-grained kernel spinlocks & cross-core wakeup bitmask
 * (valid on all SHRAM sizes >= 64Kw; strictly above SMP_NEXT_PID at 0x00E1) */
#define KLOCK_WM       (SHRAM_BASE + 0x00E4)
#define KLOCK_GFX      (SHRAM_BASE + 0x00E5)
#define KLOCK_MFS      (SHRAM_BASE + 0x00E6)
#define KLOCK_SYS      (SHRAM_BASE + 0x00E7)
#define KLOCK_DIV      (SHRAM_BASE + 0x00E8)
#define KLOCK_FPU      (SHRAM_BASE + 0x00E9)
#define KLOCK_UART     (SHRAM_BASE + 0x00EA)
#define KLOCK_C0REQ    (SHRAM_BASE + 0x00EB)
#define SMP_WAKE_MASK  (SHRAM_BASE + 0x00EC)

extern int g_boot_stage;
extern int g_boot_tiles;
extern int g_boot_mfs_lba;
extern int g_boot_kern_words;
extern int g_boot_cycles;
extern hwinfo_t g_hw;
extern hw_resource_t g_hw_resources[RES_MAX_DESCRIPTORS];
extern int g_hw_resource_count;

void res_lock(void);
void res_unlock(void);
void klock_acquire(int addr);
void klock_release(int addr);
void res_init(void);
void res_core_attach(void);

/* Atomic multi-resource provisioning for SMP tasks & userspace */
int  res_acquire_dma(int caps, int owner);
int  res_acquire_unit(int kind, int pid);
void res_release_unit(int kind, int unit_idx, int pid);
int  res_acquire_mask(int mask, int pid, int *out_div, int *out_fpu, int *out_xalu);
void res_release_pid(int pid);
int  res_count_busy(int kind);
int  res_find_class(int class_id, int instance);
int  res_bind_manifest(int owner, mexe_resource_req_t *req, int nreq,
                       int first_window, int last_window);

#endif
