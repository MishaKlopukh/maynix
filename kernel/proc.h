#ifndef MAYNIX_PROC_H
#define MAYNIX_PROC_H

#include "../include/maynix/hw.h"
#include "../include/libc/string.h"
#include "io.h"

#define MAX_PROCS     8
#define PROC_STK_SIZE 256

#define PRIO_HIGH     0
#define PRIO_NORMAL   1
#define PRIO_LOW      2

extern int  g_proc_state[MAX_PROCS];
extern char g_proc_name[128]; /* MAX_PROCS * 16 */
extern int  g_proc_ticks[MAX_PROCS];
extern int  g_proc_prio[MAX_PROCS];
extern int  g_proc_sh_off[MAX_PROCS];
extern int  g_cur_pid;
extern int  g_sched_irqs;
extern int  g_sched_switches;
extern int  g_preempt_active;

void proc_init(void);
int  proc_spawn(const char *name, int entry_addr);
int  proc_spawn_prio(const char *name, int entry_addr, int prio);
int  proc_spawn_ex(const char *name, int entry_addr, int prio, int sh_off);
void proc_run_preempt(int period);
void proc_preempt_start(int period);
void proc_preempt_stop(void);
void proc_irq_mask(void);
void proc_irq_unmask(void);
int  core_is_halted(int cid);
void smp_shutdown_workers(void);

#endif
