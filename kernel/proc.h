#ifndef MAYNIX_PROC_H
#define MAYNIX_PROC_H

#include "../include/maynix/hw.h"
#include "../include/libc/string.h"
#include "io.h"

#define MAX_PROCS     4
#define PROC_STK_SIZE 128

#define PRIO_HIGH     0
#define PRIO_NORMAL   1
#define PRIO_LOW      2

extern int  g_proc_state[MAX_PROCS];
extern char g_proc_name[64];
extern int  g_proc_ticks[MAX_PROCS];
extern int  g_proc_prio[MAX_PROCS];
extern int  g_cur_pid;
extern int  g_sched_irqs;
extern int  g_sched_switches;

void proc_init(void);
int  proc_spawn(const char *name, int entry_addr);
int  proc_spawn_prio(const char *name, int entry_addr, int prio);
void proc_run_preempt(int period);
int  core_is_halted(int cid);
void smp_shutdown_workers(void);

#endif
