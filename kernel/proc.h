#ifndef MAYNIX_PROC_H
#define MAYNIX_PROC_H

#include "../include/maynix/hw.h"
#include "../include/libc/string.h"
#include "io.h"

/* ============================================================================
 * MAYNIX Preemptive Multitasking Kernel (Hardware Timer IRQ + INT_RETI)
 *   - 4 processes (PID 0 = init/sh, PID 1..3 = concurrent user processes)
 *   - Private 128-word stack per process + dedicated 64-word ISR stack
 *   - Saves & restores all 9 live registers (RA, RB, RC, SP, FP, RP, ALU_A, ALU_B, IP)
 * ============================================================================ */

#define MAX_PROCS     4
#define PROC_STK_SIZE 128

int  g_proc_state[MAX_PROCS]; /* 0=FREE/DONE, 1=READY */
char g_proc_name[64];         /* MAX_PROCS * 16 */
int  g_proc_ip[MAX_PROCS];
int  g_proc_rp[MAX_PROCS];
int  g_proc_sp[MAX_PROCS];
int  g_proc_fp[MAX_PROCS];
int  g_proc_ra[MAX_PROCS];
int  g_proc_rb[MAX_PROCS];
int  g_proc_rc[MAX_PROCS];
int  g_proc_alua[MAX_PROCS];
int  g_proc_alub[MAX_PROCS];
int  g_proc_ticks[MAX_PROCS];
int  g_proc_stacks[512];      /* MAX_PROCS * 128 */

int  g_cur_pid;
int  g_sched_irqs;
int  g_sched_switches;

/* ISR scratch + private ISR stack */
int g_isr_ra;
int g_isr_rb;
int g_isr_rc;
int g_isr_sp;
int g_isr_fp;
int g_isr_rp;
int g_isr_alua;
int g_isr_alub;
int g_isr_ip;
int g_isr_stack[64];

static void proc_init(void) {
    int i;
    for (i = 0; i < MAX_PROCS; i++) {
        g_proc_state[i] = 0;
        g_proc_ticks[i] = 0;
        g_proc_name[i * 16] = 0;
    }
    g_proc_state[0] = 1;
    k_strncpy(&g_proc_name[0], "init", 16);
    g_cur_pid = 0;
    g_sched_irqs = 0;
    g_sched_switches = 0;
}

static void proc_exit_current(void) {
    g_proc_state[g_cur_pid] = 0;
    while (1) {}
}

static int proc_spawn(const char *name, int entry_addr) {
    int pid;
    for (pid = 1; pid < MAX_PROCS; pid++) {
        if (g_proc_state[pid] == 0) {
            int sp_top = (int)g_proc_stacks + pid * PROC_STK_SIZE + PROC_STK_SIZE - 4;
            k_strncpy(&g_proc_name[pid * 16], name, 16);
            g_proc_ip[pid]    = entry_addr;
            g_proc_rp[pid]    = fn_addr(proc_exit_current);
            g_proc_sp[pid]    = sp_top;
            g_proc_fp[pid]    = sp_top;
            g_proc_ra[pid]    = 0;
            g_proc_rb[pid]    = 0;
            g_proc_rc[pid]    = 0;
            g_proc_alua[pid]  = 0;
            g_proc_alub[pid]  = 0;
            g_proc_ticks[pid] = 0;
            g_proc_state[pid] = 1;
            return pid;
        }
    }
    return -1;
}

static int proc_any_user_ready(void) {
    int i;
    for (i = 1; i < MAX_PROCS; i++) {
        if (g_proc_state[i] == 1) return 1;
    }
    return 0;
}

static void sched_tick(void) {
    int cur = g_cur_pid;
    g_proc_ip[cur]   = g_isr_ip;
    g_proc_rp[cur]   = g_isr_rp;
    g_proc_sp[cur]   = g_isr_sp;
    g_proc_fp[cur]   = g_isr_fp;
    g_proc_ra[cur]   = g_isr_ra;
    g_proc_rb[cur]   = g_isr_rb;
    g_proc_rc[cur]   = g_isr_rc;
    g_proc_alua[cur] = g_isr_alua;
    g_proc_alub[cur] = g_isr_alub;
    g_proc_ticks[cur]++;
    g_sched_irqs++;

    int next = cur;
    int tries;
    for (tries = 1; tries <= MAX_PROCS; tries++) {
        int cand = (cur + tries) & 3;
        if (g_proc_state[cand] == 1) {
            next = cand;
            break;
        }
    }
    if (next != cur) {
        g_sched_switches++;
        g_cur_pid = next;
    }

    g_isr_ip   = g_proc_ip[g_cur_pid];
    g_isr_rp   = g_proc_rp[g_cur_pid];
    g_isr_sp   = g_proc_sp[g_cur_pid];
    g_isr_fp   = g_proc_fp[g_cur_pid];
    g_isr_ra   = g_proc_ra[g_cur_pid];
    g_isr_rb   = g_proc_rb[g_cur_pid];
    g_isr_rc   = g_proc_rc[g_cur_pid];
    g_isr_alua = g_proc_alua[g_cur_pid];
    g_isr_alub = g_proc_alub[g_cur_pid];
}

static void proc_run_preempt(int period) {
    asm("    JMP _mx_isr_end");
    asm("_mx_preempt_isr:");
    asm("    #RA ~> _g_g_isr_ra");
    asm("    #RB ~> _g_g_isr_rb");
    asm("    #RC ~> _g_g_isr_rc");
    asm("    #SP ~> _g_g_isr_sp");
    asm("    #FP ~> _g_g_isr_fp");
    asm("    #RP ~> _g_g_isr_rp");
    asm("    #ALU_A ~> _g_g_isr_alua");
    asm("    #ALU_B ~> _g_g_isr_alub");
    asm("    #0x3D ~> _g_g_isr_ip");
    asm("    1 ~> 0x3A");
    asm("    _g_g_isr_stack + 60 ~> SP");
    asm("    CALL fn_sched_tick");
    asm("    1 ~> 0x3A");
    asm("    #_g_g_isr_alua ~> ALU_A");
    asm("    #_g_g_isr_alub ~> ALU_B");
    asm("    #_g_g_isr_sp ~> SP");
    asm("    #_g_g_isr_fp ~> FP");
    asm("    #_g_g_isr_rp ~> RP");
    asm("    #_g_g_isr_ra ~> RA");
    asm("    #_g_g_isr_rb ~> RB");
    asm("    #_g_g_isr_rc ~> RC");
    asm("    #_g_g_isr_ip ~> 0x3E");
    asm("_mx_isr_end:");

    g_sched_irqs = 0;
    g_sched_switches = 0;
    g_cur_pid = 0;
    g_proc_state[0] = 1;
    asm("    _mx_preempt_isr ~> 0x38");
    poke(MMIO_INT_PEND, 1);
    poke(MMIO_INT_PERIOD, period);
    poke(MMIO_INT_ENABLE, 1);

    while (proc_any_user_ready()) {}

    poke(MMIO_INT_ENABLE, 0);
    poke(MMIO_INT_PERIOD, 0);
    poke(MMIO_INT_PEND, 1);
}

static int core_is_halted(int cid) {
    mux_map(SCRATCH_WIN, TILE_CORE_CTRL0 + cid, 0);
    return peek(SCRATCH_BASE + CCTRL_HALTED);
}

static void smp_shutdown_workers(void) {
    int nc = hw_core_count();
    int c;
    int ptr = SHRAM_BASE + 0x100 + 7 * 8;
    poke(ptr + 0, 0);
    for (c = 1; c < nc; c++) {
        if (!core_is_halted(c)) poke(MBOX0_BASE + 0, 7);
    }
}

#endif
