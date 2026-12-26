#include "proc.h"
#include "vmm.h"
#include "res.h"
#include "../user/wm.h"

int  g_proc_state[MAX_PROCS];
char g_proc_name[128]; /* MAX_PROCS * 16 */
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
int  g_proc_prio[MAX_PROCS];
int  g_proc_slice[MAX_PROCS];
int  g_proc_wait[MAX_PROCS];
int  g_proc_sh_off[MAX_PROCS];
int  g_proc_stacks[600]; /* 3 * 200w LRAM fallback on 64Kw SHRAM; >=256Kw SHRAM uses 7 * 512w in USER_WIN_B! */

int  g_cur_pid;
int  g_sched_irqs;
int  g_sched_switches;
int  g_preempt_active;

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

void proc_init(void) {
    int i;
    for (i = 0; i < MAX_PROCS; i++) {
        g_proc_state[i] = 0;
        g_proc_ticks[i] = 0;
        g_proc_prio[i]  = PRIO_NORMAL;
        g_proc_slice[i] = 2;
        g_proc_wait[i]  = 0;
        g_proc_sh_off[i] = 0;
        g_proc_name[i * 16] = 0;
    }
    g_proc_state[0] = 1;
    g_proc_prio[0]  = PRIO_LOW;
    k_strncpy(&g_proc_name[0], "init", 16);
    g_cur_pid = 0;
    g_sched_irqs = 0;
    g_sched_switches = 0;
    g_preempt_active = 0;

    asm("    JMP _mx_fault_end");
    asm("_mx_fault_isr:");
    asm("    #0x3D ~> _g_g_isr_ip");
    asm("    _g_g_isr_stack + 60 ~> SP");
    asm("    CALL fn_proc_handle_fault");
    asm("    #_g_g_isr_ip ~> RC");
    asm("    JMP_IF #RC, _mx_fault_reti");
    asm("    0xFE00 ~> SP");
    asm("    0xFE00 ~> FP");
    asm("    0 ~> 0x3E");
    asm("    JMP fn_sh_main");
    asm("_mx_fault_reti:");
    asm("    #_g_g_isr_alua ~> ALU_A");
    asm("    #_g_g_isr_alub ~> ALU_B");
    asm("    #_g_g_isr_sp ~> SP");
    asm("    #_g_g_isr_fp ~> FP");
    asm("    #_g_g_isr_rp ~> RP");
    asm("    #_g_g_isr_ra ~> RA");
    asm("    #_g_g_isr_rb ~> RB");
    asm("    #_g_g_isr_rc ~> RC");
    asm("    #_g_g_isr_ip ~> 0x3E");
    asm("_mx_fault_end:");
    asm("    _mx_fault_isr ~> 0x3F");
}

static void proc_exit_current(void) {
    g_proc_state[g_cur_pid] = 0;
    if (g_preempt_active) poke(MMIO_INT_ENABLE, 1);
    while (1) {}
}

static void fault_puts(const char *s) {
    int i = 0;
    while (s[i]) { putc(s[i]); i++; }
}

void proc_handle_fault(void) {
    int bad = peek(MMIO_FAULT_VEC);
    int pid = g_cur_pid;
    fault_puts("\n[fault] pid="); putc('0' + (pid & 7));
    fault_puts(" ("); fault_puts(&g_proc_name[pid * 16]);
    fault_puts(") killed: bad addr=0x");
    int i;
    for (i = 7; i >= 0; i--) {
        int d = (bad >> (i * 4)) & 15;
        putc((d < 10) ? ('0' + d) : ('a' + d - 10));
    }
    putc('\n');
    if (pid > 0 && g_preempt_active) {
        g_proc_state[pid] = 0;
        g_proc_sh_off[pid] = 0;
        wm_on_pid_exit(pid);
        sched_tick();
    } else {
        /* Foreground process fault: reset stack & return cleanly to sh_main */
        g_isr_ip = 0;
        poke(MMIO_INT_ENABLE, 0);
        g_preempt_active = 0;
        g_cur_pid = 0;
    }
}

static int prio_quantum(int prio) {
    if (prio == PRIO_HIGH) return 3;
    if (prio == PRIO_LOW)  return 1;
    return 2;
}

int proc_spawn_ex(const char *name, int entry_addr, int prio, int sh_off) {
    int max_p = (g_hw.shram_words >= 0x40000) ? MAX_PROCS : 4;
    int pid;
    for (pid = 1; pid < max_p; pid++) {
        if (g_proc_state[pid] == 0) {
            int sp_top;
            if (g_hw.shram_words >= 0x40000) {
                /* Map 16Kw SHRAM stack bank (0x30000) into USER_WIN_B (0x70000): 7 * 512w stacks! */
                vmm_map_win(USER_WIN_B, TILE_SHRAM, 0x30000);
                sp_top = USER_WIN_B_BASE + (pid - 1) * 512 + 508;
            } else {
                sp_top = (int)g_proc_stacks + (pid - 1) * 200 + 196;
            }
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
            g_proc_prio[pid]  = prio;
            g_proc_slice[pid] = prio_quantum(prio);
            g_proc_wait[pid]  = 0;
            g_proc_sh_off[pid] = sh_off;
            g_proc_state[pid] = 1;
            return pid;
        }
    }
    return -1;
}

int proc_spawn_prio(const char *name, int entry_addr, int prio) {
    return proc_spawn_ex(name, entry_addr, prio, 0);
}

int proc_spawn(const char *name, int entry_addr) {
    return proc_spawn_prio(name, entry_addr, PRIO_NORMAL);
}

static int proc_any_user_ready(void) {
    int i;
    for (i = 1; i < MAX_PROCS; i++) if (g_proc_state[i] == 1) return 1;
    return 0;
}

void sched_tick(void) {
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
    if (g_proc_slice[cur] > 0) g_proc_slice[cur]--;

    /* Priority + anti-starvation aging selection */
    int i;
    for (i = 0; i < MAX_PROCS; i++) {
        if (i != cur && g_proc_state[i] == 1) g_proc_wait[i]++;
    }

    int next = cur;
    if (g_proc_state[cur] != 1 || g_proc_slice[cur] <= 0) {
        int best_eff = 99, tries;
        for (tries = 1; tries <= MAX_PROCS; tries++) {
            int cand = (cur + tries) & (MAX_PROCS - 1);
            if (g_proc_state[cand] != 1) continue;
            int eff = g_proc_prio[cand];
            if (g_proc_wait[cand] >= 6 && eff > 0) eff--;
            if (eff < best_eff) { best_eff = eff; next = cand; }
        }
        g_proc_slice[next] = prio_quantum(g_proc_prio[next]);
        g_proc_wait[next]  = 0;
    }
    if (next != cur) {
        g_sched_switches++;
        g_cur_pid = next;
        if (g_proc_sh_off[next] != 0) {
            int saved_mux_idx = peek(0x0008);
            vmm_map_win(USER_WIN_A, TILE_SHRAM, g_proc_sh_off[next]);
            poke(0x0008, saved_mux_idx);
        }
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

void proc_run_preempt(int period) {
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
    g_preempt_active = 1;
    asm("    _mx_preempt_isr ~> 0x38");
    poke(MMIO_INT_PEND, 1);
    poke(MMIO_INT_PERIOD, period);
    poke(MMIO_INT_ENABLE, 1);

    while (proc_any_user_ready()) {}

    poke(MMIO_INT_ENABLE, 0);
    poke(MMIO_INT_PERIOD, 0);
    poke(MMIO_INT_PEND, 1);
    g_preempt_active = 0;
}

void proc_preempt_start(int period) {
    if (g_preempt_active) return;
    g_cur_pid = 0;
    g_proc_state[0] = 1;
    g_preempt_active = 1;
    asm("    _mx_preempt_isr ~> 0x38");
    poke(MMIO_INT_PEND, 1);
    poke(MMIO_INT_PERIOD, period);
    poke(MMIO_INT_ENABLE, 1);
}

void proc_preempt_stop(void) {
    if (!g_preempt_active) return;
    poke(MMIO_INT_ENABLE, 0);
    poke(MMIO_INT_PERIOD, 0);
    poke(MMIO_INT_PEND, 1);
    g_preempt_active = 0;
    g_cur_pid = 0;
}

void proc_irq_mask(void) {
    if (g_preempt_active) poke(MMIO_INT_ENABLE, 0);
}

void proc_irq_unmask(void) {
    if (g_preempt_active) poke(MMIO_INT_ENABLE, 1);
}

int core_is_halted(int cid) {
    mux_map(SCRATCH_WIN, TILE_CORE_CTRL0 + cid, 0);
    return peek(SCRATCH_BASE + CCTRL_HALTED);
}

void smp_shutdown_workers(void) {
    int nc = hw_core_count(), c;
    int ptr = SHRAM_BASE + 0x100 + 7 * 8;
    poke(ptr + 0, 0);
    for (c = 1; c < nc; c++) {
        if (!core_is_halted(c)) poke(MBOX0_BASE + 0, 7);
    }
}
