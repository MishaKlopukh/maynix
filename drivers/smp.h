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
/* Keep all parent PIDs above the locks and wake mask at 0xE4..0xEC. */
#define SMP_PARENTS      (SMP_RQ_BASE - SMP_RQ_SLOTS)

/* Shared per-SMP-task context arena (0x1D800..0x1DBFF, 8 * 128w) */
#define SMP_CTX_SH_OFF    0x1D800
#define SMP_CTX_SLOTS     8
#define SMP_CTX_WORDS     128
#define SMP_CTX_BASE      (SHRAM_BASE + SMP_CTX_SH_OFF)
#define SMP_CTX_F_PREEMPT 1
#define SMP_CTX_F_NOWAIT  2
/* Last two context words are outside the 98-word argv pool. */
#define SMP_CTX_SERVICE 126
#define SMP_CTX_PRIORITY 127
#define SMP_RQ_SERVICE_SHIFT 16

/* Core 0 spawn relay mailbox (0x1DFF0..0x1DFFF, 16w) */
#define SMP_REAP_BASE     (SHRAM_BASE + 0x1DC00) /* PID and parent pairs, then synthetic PID counter */
#define C0REQ_BASE        (SHRAM_BASE + 0x1DFF0)
#define SMP_SERVICE_STOPPING (C0REQ_BASE + 10)

/* Core states */
#define SMP_CORE_OFFLINE   0
#define SMP_CORE_BSP       1
#define SMP_CORE_IDLE      2
#define SMP_CORE_RUN       3
#define SMP_CORE_HALTED    5

/* Run queue task states */
#define SMP_TASK_FREE    0
#define SMP_TASK_READY   1
#define SMP_TASK_RUNNING 2
#define SMP_TASK_DONE    3

/* Task kinds */
#define SMP_KIND_MEXE    1
#define SMP_KIND_FN      2
#define SMP_KIND_USER_FN 3
#define SMP_KIND_MEX2    4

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
int  smp_cur_pid(void);
int  smp_cur_rq_slot(void);
int  smp_cur_is_preempt(void);
int  smp_check_killed(void);

int  smp_spawn_fn(int fn_entry, int arg0, int arg1, const char *name);
int  smp_spawn_fn_ex(int fn_entry, int arg0, int arg1, int prio, int res_mask, const char *name);
int  smp_spawn_user_fn(int fn_entry, int arg0, int user_sh_off, int prio, int res_mask, const char *name);
int  smp_spawn_mexe(int mfs_slot, int mfs_size, const char *name);
int  smp_spawn_mex2(int entry, int sh_off, int slot, const char *name);
int  smp_spawn_mex2_ex(int entry, int sh_off, int slot, int ctx_idx, const char *name, int *out_pid);
int  smp_wait_slot(int slot, int *out_rc, int *out_cid);

#endif
