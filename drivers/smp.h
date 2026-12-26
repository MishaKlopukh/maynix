#ifndef MAYNIX_DRV_SMP_H
#define MAYNIX_DRV_SMP_H

#include "../include/maynix/hw.h"

/* Shared SHRAM SMP Core Table & Process Run Queue (Bank 0) */
#define SMP_MAX_CORES    16
#define SMP_CORE_TABLE   (SHRAM_BASE + 0x0020) /* 16 cores * 8 words = 0x80 */
#define SMP_SHUTDOWN     (SHRAM_BASE + 0x00E0)
#define SMP_NEXT_PID     (SHRAM_BASE + 0x00E1)
#define SMP_RQ_BASE      (SHRAM_BASE + 0x0100) /* 16 slots * 16 words */
#define SMP_RQ_SLOTS     16

/* Core states */
#define SMP_CORE_OFFLINE   0
#define SMP_CORE_BSP       1
#define SMP_CORE_IDLE      2
#define SMP_CORE_RUN       3
#define SMP_CORE_TOOLCHAIN 4
#define SMP_CORE_HALTED    5

/* Run queue task states */
#define SMP_TASK_FREE    0
#define SMP_TASK_READY   1
#define SMP_TASK_RUNNING 2
#define SMP_TASK_DONE    3

/* Task kinds */
#define SMP_KIND_MEXE    1
#define SMP_KIND_FN      2

int  drv_core_is_halted(int cid);
void drv_core_send_ipi(int cid, int mask);
void drv_core_boot_program(int cid, int *code, int n_words, int entry_addr,
                           int irq_vec, int irq_en);

void drv_smp_boot_all(void);
void smp_ap_main(void);
void smp_shutdown_all(void);
void smp_mark_core_state(int cid, int st);
int  smp_core_state(int cid);
int  smp_core_jobs(int cid);

int  smp_cur_arg0(void);
int  smp_cur_arg1(void);
int  smp_cur_div(void);
int  smp_cur_fpu(void);
int  smp_cur_xalu(void);

int  smp_spawn_fn(int fn_entry, int arg0, int arg1, const char *name);
int  smp_spawn_fn_ex(int fn_entry, int arg0, int arg1, int prio, int res_mask, const char *name);
int  smp_spawn_mexe(int mfs_slot, int mfs_size, const char *name);
int  smp_wait_slot(int slot, int *out_rc, int *out_cid);
void smp_wait_all(void);

#endif
