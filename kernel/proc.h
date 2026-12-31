#ifndef MAYNIX_PROC_H
#define MAYNIX_PROC_H

#include "../include/maynix/hw.h"
#include "../include/libc/string.h"
#include "io.h"

#ifdef __MAYN64__
#define MAX_PROCS     1024
#else
#define MAX_PROCS     32
#endif

#define PRIO_HIGH     0
#define PRIO_NORMAL   1
#define PRIO_LOW      2

#define PROC_FREE     0
#define PROC_RUNNABLE 1
#define PROC_SLEEPING 2
#define PROC_ZOMBIE   3
#define PROC_STOPPED  4
#define PROC_BLOCKED  5
#define PROC_QUEUED   6  /* thread_spawn, awaiting thread_run */

extern int  g_cur_pid;
extern int  g_proc_high_pid;
extern int  g_sched_irqs;
extern int  g_sched_switches;
extern int  g_preempt_active;
extern int  g_fault_handler;

void proc_init(void);
int  proc_max(void);
int  proc_get_state(int pid);
void proc_set_state(int pid, int st);
int  proc_get_prio(int pid);
void proc_set_prio(int pid, int prio);
int  proc_get_ticks(int pid);
int  proc_get_sh_off(int pid);
void proc_set_sh_off(int pid, int off);
int  proc_get_ppid(int pid);
void proc_set_ppid(int pid, int parent);
int  proc_get_wchan(int pid);
void proc_set_wchan(int pid, int wchan);
int  proc_get_sig_pend(int pid);
void proc_set_sig_pend(int pid, int mask);
int  proc_get_sig_mask(int pid);
void proc_set_sig_mask(int pid, int mask);
int  proc_get_sig_ign(int pid);
void proc_set_sig_ign(int pid, int mask);
int  proc_get_exit_sig(int pid);
void proc_set_exit_sig(int pid, int sig);
void proc_get_name(int pid, char *out);
void proc_clear_name(int pid);
int  proc_count_active(void);
int  proc_count_sharing(int pid);
int  proc_stk_words(void);
void proc_sleep_cyc(int cycles);
void proc_yield(void);
void proc_block_on(int wchan);
void proc_wake_chan(int wchan);
void smp_wake_signal(int bit);

int  proc_spawn(const char *name, int entry_addr);
int  proc_spawn_prio(const char *name, int entry_addr, int prio);
int  proc_spawn_ex(const char *name, int entry_addr, int prio, int sh_off);
int  proc_spawn_thread(const char *name, int entry_addr, int task_slot);
int  proc_thread_slot(int pid);
void proc_run_preempt(int period);
void proc_preempt_start(int period);
void proc_preempt_stop(void);
void proc_irq_mask(void);
void proc_irq_unmask(void);

#endif
