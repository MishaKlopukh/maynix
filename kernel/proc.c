/* ============================================================================
 * MAYNIX Preemptive Priority Process Scheduler (`kernel/proc.c`)
 *
 *   Architecture-scaled PCB & Stack Architecture:
 *     - MAYN64 (`-D__MAYN64__`): up to 1,024 concurrent processes!
 *     - MAYN32 (`-D__MAYN32__`): up to 32 concurrent processes!
 *     - On >=256Kw SHRAM: PCBs live in SHRAM (0x10000, 32w/PCB, 0 LRAM!) and
 *       every process gets its own private SHRAM stack mapped into USER_WIN_B
 *       (0x70000) alongside its private MEX2 code/data bank in USER_WIN_A
 *       (0x60000), both swapped atomically on every timer-IRQ context switch!
 *     - On 64Kw SHRAM (RTL / minimal emu): compact 4-slot LRAM fallback.
 * ============================================================================ */

#include "proc.h"
#include "vmm.h"
#include "res.h"
#include "syscall.h"

#define PCB_WORDS      32
#define PCB_STATE      0
#define PCB_IP         1
#define PCB_RP         2
#define PCB_SP         3
#define PCB_FP         4
#define PCB_RA         5
#define PCB_RB         6
#define PCB_RC         7
#define PCB_ALUA       8
#define PCB_ALUB       9
#define PCB_TICKS      10
#define PCB_PRIO       11
#define PCB_SLICE      12
#define PCB_WAIT       13
#define PCB_SH_OFF     14
#define PCB_STK_OFF    15
#define PCB_NAME0      16 /* 4 words = 16 chars */
#define PCB_PPID       20
#define PCB_THREAD_TS  21 /* shared task slot + 1, zero for a process */
#define PCB_WAKE       22
#define PCB_STK_TOP    23
#define PCB_WINB_OFF   24
#define PCB_EXIT_FP    25
#define PCB_SIG_PEND   26
#define PCB_SIG_MASK   27
#define PCB_SIG_IGN    28
#define PCB_PGID       29
#define PCB_WCHAN      30
#define PCB_EXIT_SIG   31

extern int g_exit_fp_cur;

#define PCB_SHRAM_BASE 0x10000

/* Compact LRAM fallback when SHRAM < 256Kw (e.g. 64Kw RTL) */
static int g_lram_pcb[4 * PCB_WORDS];
#ifdef __MAYN64__
#define LRAM_STK_WORDS 160
#else
#define LRAM_STK_WORDS 128
#endif
static int g_lram_stacks[3 * LRAM_STK_WORDS]; /* PIDs 1..3 */

int g_cur_pid;
int g_proc_high_pid;
int g_sched_irqs;
int g_sched_switches;
int g_preempt_active;
int g_fault_handler;

int g_isr_ra;
int g_isr_rb;
int g_isr_rc;
int g_isr_sp;
int g_isr_fp;
int g_isr_rp;
int g_isr_alua;
int g_isr_alub;
int g_isr_ip;
#ifdef __MAYN64__
int g_isr_stack[96];
#else
int g_isr_stack[64];
#endif

static int proc_use_shram(void) {
    return (g_hw.shram_words >= 0x40000);
}

int proc_max(void) {
    if (!proc_use_shram()) return 4;
    if (g_hw.shram_words >= 0x140000) {
#ifdef __MAYN64__
        if (g_hw.shram_words < 0x800000) return 448;
#endif
        return MAX_PROCS;
    }
    int m = 16;
    return (m < MAX_PROCS) ? m : MAX_PROCS;
}

int proc_stk_words(void) {
#ifdef __MAYN64__
    if (g_hw.shram_words >= 0x2000000) return 0x2000; /* 8Kw (64 KB) on >=32Mw SHRAM */
    if (g_hw.shram_words >= 0x800000)  return 0x1000; /* 4Kw (32 KB) on >=8Mw SHRAM */
    if (g_hw.shram_words >= 0x140000)  return 0x800;  /* 2Kw (16 KB) on >=1.25Mw SHRAM */
#else
    if (g_hw.shram_words >= 0x140000)  return 0x1000; /* 4Kw (16 KB) on >=1.25Mw SHRAM */
#endif
    if (g_hw.shram_words >= 0x40000)   return 0x200;  /* 512w on 256Kw SHRAM */
    return LRAM_STK_WORDS;
}

/* PID 0 retains its boot stack. Its unused first 0x800 words at 0x20000
 * are reserved for the init RPC mailbox (SYS_SERVICE). */
static int proc_stk_sh_off(int pid) {
    if (g_hw.shram_words >= 0x140000) return 0x20000 + pid * proc_stk_words();
    return 0x12000 + pid * 0x200;
}

static int proc_stk_top_vaddr(int pid) {
    return SHRAM_BASE + proc_stk_sh_off(pid) + proc_stk_words() - 4;
}

/* Direct PCB access (caller must have SCRATCH_WIN mapped to PCB_SHRAM_BASE when proc_use_shram()) */
static int pcb_rd_raw(int pid, int fld) {
    if (proc_use_shram()) return peek(SCRATCH_BASE + pid * PCB_WORDS + fld);
    return g_lram_pcb[pid * PCB_WORDS + fld];
}

static void pcb_wr_raw(int pid, int fld, int val) {
    if (proc_use_shram()) poke(SCRATCH_BASE + pid * PCB_WORDS + fld, val);
    else g_lram_pcb[pid * PCB_WORDS + fld] = val;
}

static int pcb_rd(int pid, int fld) {
    if (!proc_use_shram()) return g_lram_pcb[pid * PCB_WORDS + fld];
    int en = peek(MMIO_INT_ENABLE);
    if (en) poke(MMIO_INT_ENABLE, 0);
    int sm = peek(0x0008), st = g_win_tile[SCRATCH_WIN], so = g_win_off[SCRATCH_WIN];
    vmm_map_win(SCRATCH_WIN, TILE_SHRAM, PCB_SHRAM_BASE);
    int v = peek(SCRATCH_BASE + pid * PCB_WORDS + fld);
    vmm_map_win(SCRATCH_WIN, st, so);
    poke(0x0008, sm);
    if (en) poke(MMIO_INT_ENABLE, 1);
    return v;
}

static void pcb_wr(int pid, int fld, int val) {
    if (!proc_use_shram()) { g_lram_pcb[pid * PCB_WORDS + fld] = val; return; }
    int en = peek(MMIO_INT_ENABLE);
    if (en) poke(MMIO_INT_ENABLE, 0);
    int sm = peek(0x0008), st = g_win_tile[SCRATCH_WIN], so = g_win_off[SCRATCH_WIN];
    vmm_map_win(SCRATCH_WIN, TILE_SHRAM, PCB_SHRAM_BASE);
    poke(SCRATCH_BASE + pid * PCB_WORDS + fld, val);
    vmm_map_win(SCRATCH_WIN, st, so);
    poke(0x0008, sm);
    if (en) poke(MMIO_INT_ENABLE, 1);
}

static void pcb_set_name_raw(int pid, const char *name) {
    char tmp[16];
    int k;
    for (k = 0; k < 16; k++) tmp[k] = 0;
    if (name) strncpy(tmp, name, 16);
    for (k = 0; k < 4; k++) {
        int w = ((tmp[k * 4 + 0] & 255) << 24) | ((tmp[k * 4 + 1] & 255) << 16) |
                ((tmp[k * 4 + 2] & 255) << 8)  | (tmp[k * 4 + 3] & 255);
        pcb_wr_raw(pid, PCB_NAME0 + k, w);
    }
}

void proc_get_name(int pid, char *out) {
    int k;
    for (k = 0; k < 4; k++) {
        int w = pcb_rd(pid, PCB_NAME0 + k);
        out[k * 4 + 0] = (w >> 24) & 255;
        out[k * 4 + 1] = (w >> 16) & 255;
        out[k * 4 + 2] = (w >> 8)  & 255;
        out[k * 4 + 3] = w & 255;
    }
    out[15] = 0;
}

void proc_clear_name(int pid) {
    int k;
    for (k = 0; k < 4; k++) pcb_wr(pid, PCB_NAME0 + k, 0);
}

int  proc_get_state(int pid)           { return pcb_rd(pid, PCB_STATE); }
void proc_set_state(int pid, int st)   { pcb_wr(pid, PCB_STATE, st); }
int  proc_get_prio(int pid)            { return pcb_rd(pid, PCB_PRIO); }
void proc_set_prio(int pid, int prio)  {
    if (prio < PRIO_HIGH) prio = PRIO_HIGH;
    if (prio > PRIO_LOW)  prio = PRIO_LOW;
    pcb_wr(pid, PCB_PRIO, prio);
}
int  proc_get_ticks(int pid)           { return pcb_rd(pid, PCB_TICKS); }
int  proc_get_sh_off(int pid)          { return pcb_rd(pid, PCB_SH_OFF); }
void proc_set_sh_off(int pid, int off) { pcb_wr(pid, PCB_SH_OFF, off); }
int  proc_get_ppid(int pid)            { return pcb_rd(pid, PCB_PPID); }
void proc_set_ppid(int pid, int parent) { pcb_wr(pid, PCB_PPID, parent); }
int  proc_get_wchan(int pid)           { return pcb_rd(pid, PCB_WCHAN); }
void proc_set_wchan(int pid, int wc)   { pcb_wr(pid, PCB_WCHAN, wc); }
int  proc_get_sig_pend(int pid)        { return pcb_rd(pid, PCB_SIG_PEND); }
void proc_set_sig_pend(int pid, int m) { pcb_wr(pid, PCB_SIG_PEND, m); }
int  proc_get_sig_mask(int pid)        { return pcb_rd(pid, PCB_SIG_MASK); }
void proc_set_sig_mask(int pid, int m) { pcb_wr(pid, PCB_SIG_MASK, m); }
int  proc_get_sig_ign(int pid)         { return pcb_rd(pid, PCB_SIG_IGN); }
void proc_set_sig_ign(int pid, int m)  { pcb_wr(pid, PCB_SIG_IGN, m); }
int  proc_get_exit_sig(int pid)        { return pcb_rd(pid, PCB_EXIT_SIG); }
void proc_set_exit_sig(int pid, int s) { pcb_wr(pid, PCB_EXIT_SIG, s); }

int proc_count_active(void) {
    int en = peek(MMIO_INT_ENABLE);
    if (en) poke(MMIO_INT_ENABLE, 0);
    int sm = peek(0x0008), st = g_win_tile[SCRATCH_WIN], so = g_win_off[SCRATCH_WIN];
    if (proc_use_shram()) vmm_map_win(SCRATCH_WIN, TILE_SHRAM, PCB_SHRAM_BASE);
    int cnt = 0, i;
    for (i = 1; i <= g_proc_high_pid; i++) {
        int s = pcb_rd_raw(i, PCB_STATE);
        if (s != PROC_FREE && s != PROC_ZOMBIE) cnt++;
    }
    if (proc_use_shram()) { vmm_map_win(SCRATCH_WIN, st, so); poke(0x0008, sm); }
    if (en) poke(MMIO_INT_ENABLE, 1);
    return cnt;
}

int proc_count_sharing(int pid) {
    int en = peek(MMIO_INT_ENABLE);
    if (en) poke(MMIO_INT_ENABLE, 0);
    int sm = peek(0x0008), st = g_win_tile[SCRATCH_WIN], so = g_win_off[SCRATCH_WIN];
    if (proc_use_shram()) vmm_map_win(SCRATCH_WIN, TILE_SHRAM, PCB_SHRAM_BASE);
    int my_sh = pcb_rd_raw(pid, PCB_SH_OFF);
    int cnt = 0, i;
    for (i = 1; i <= g_proc_high_pid; i++) {
        int s = pcb_rd_raw(i, PCB_STATE);
        /* The caller waiting in thread_run cannot service a pipe. */
        if (s != PROC_FREE && s != PROC_ZOMBIE && pcb_rd_raw(i, PCB_THREAD_TS) &&
            pcb_rd_raw(i, PCB_SH_OFF) == my_sh) cnt++;
    }
    if (proc_use_shram()) { vmm_map_win(SCRATCH_WIN, st, so); poke(0x0008, sm); }
    if (en) poke(MMIO_INT_ENABLE, 1);
    return cnt;
}

static void proc_exit_current(void) {
    pcb_wr(g_cur_pid, PCB_STATE, 0);
    if (g_preempt_active) poke(MMIO_INT_ENABLE, 1);
    while (1) {}
}

static void fault_puts(const char *s) {
    int i = 0;
    while (s[i]) { putc(s[i]); i++; }
}

void sched_tick(void);

void proc_handle_fault(void) {
    int bad = peek(MMIO_FAULT_VEC);
    int pid = g_cur_pid;
    char pname[16];
    proc_get_name(pid, pname);
    fault_puts("\n[fault] pid=");
    if (pid >= 10) putc('0' + (pid / 10) % 10);
    putc('0' + (pid % 10));
    fault_puts(" ("); fault_puts(pname);
    fault_puts(") killed: bad addr=0x");
    int i;
    for (i = 7; i >= 0; i--) {
        int d = (bad >> (i * 4)) & 15;
        putc((d < 10) ? ('0' + d) : ('a' + d - 10));
    }
    int fip = peek(MMIO_INT_SAVED_IP);
    fault_puts(" ip=0x");
    for (i = 7; i >= 0; i--) {
        int d = (fip >> (i * 4)) & 15;
        putc((d < 10) ? ('0' + d) : ('a' + d - 10));
    }
    putc('\n');
    if (pid > 0 && g_preempt_active) {
        pcb_wr(pid, PCB_STATE, 0);
        pcb_wr(pid, PCB_SH_OFF, 0);
        ksys_on_preempt_exit(pid);
        sched_tick();
    } else {
        g_isr_ip = 0;
        poke(MMIO_INT_ENABLE, 0);
        g_preempt_active = 0;
        g_cur_pid = 0;
    }
}

void proc_init(void) {
    int maxp = proc_max();
    int sm = peek(0x0008), st = g_win_tile[SCRATCH_WIN], so = g_win_off[SCRATCH_WIN];
    if (proc_use_shram()) vmm_map_win(SCRATCH_WIN, TILE_SHRAM, PCB_SHRAM_BASE);
    int i;
    for (i = 0; i < maxp; i++) {
        pcb_wr_raw(i, PCB_STATE, 0);
        pcb_wr_raw(i, PCB_TICKS, 0);
        pcb_wr_raw(i, PCB_PRIO, PRIO_NORMAL);
        pcb_wr_raw(i, PCB_SLICE, 2);
        pcb_wr_raw(i, PCB_WAIT, 0);
        pcb_wr_raw(i, PCB_SH_OFF, 0);
        pcb_wr_raw(i, PCB_STK_OFF, 0);
        pcb_wr_raw(i, PCB_WINB_OFF, 0);
        pcb_wr_raw(i, PCB_EXIT_FP, 0);
        pcb_wr_raw(i, PCB_SIG_PEND, 0);
        pcb_wr_raw(i, PCB_SIG_MASK, 0);
        pcb_wr_raw(i, PCB_SIG_IGN, 0);
        pcb_wr_raw(i, PCB_PGID, 0);
        pcb_wr_raw(i, PCB_WCHAN, 0);
        pcb_wr_raw(i, PCB_EXIT_SIG, 0);
        pcb_wr_raw(i, PCB_NAME0, 0);
    }
    pcb_wr_raw(0, PCB_STATE, 1);
    pcb_wr_raw(0, PCB_PRIO, PRIO_LOW);
    pcb_set_name_raw(0, "init");
    if (proc_use_shram()) { vmm_map_win(SCRATCH_WIN, st, so); poke(0x0008, sm); }

    g_cur_pid = 0;
    g_proc_high_pid = 0;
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
    asm("    JMP fn_kernel_init_shell");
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
    asm("    _mx_fault_isr ~> _g_g_fault_handler");
}

static int prio_quantum(int prio) {
    /* Modern MLFQ-style quanta: interactive HIGH gets lowest latency */
    if (prio == PRIO_HIGH) return 2;
    if (prio == PRIO_LOW)  return 6;
    return 4;
}

void proc_sleep_cyc(int cycles) {
    if (cycles <= 0) return;
    int wake = hw_cycles() + cycles;
    if (!g_preempt_active) {
        while (hw_cycles() < wake) {}
        return;
    }
    int pid = g_cur_pid;
    while (hw_cycles() < wake) {
        int pend = pcb_rd(pid, PCB_SIG_PEND) & ~pcb_rd(pid, PCB_SIG_MASK);
        if (pend != 0) break;
        pcb_wr(pid, PCB_WAKE, wake);
        pcb_wr(pid, PCB_STATE, PROC_SLEEPING);
        poke(MMIO_INT_TRIG, 1); /* voluntary IRQ yield */
    }
}

void proc_yield(void) {
    if (!g_preempt_active) return;
    pcb_wr(g_cur_pid, PCB_SLICE, 0);
    poke(MMIO_INT_TRIG, 1);
}

void proc_block_on(int wchan) {
    if (!g_preempt_active) return;
    pcb_wr(g_cur_pid, PCB_WCHAN, wchan);
    pcb_wr(g_cur_pid, PCB_STATE, PROC_BLOCKED);
    poke(MMIO_INT_TRIG, 1);
}

void smp_wake_signal(int bit) {
    if (bit == 0) return;
    res_lock();
    poke(SMP_WAKE_MASK, peek(SMP_WAKE_MASK) | bit);
    res_unlock();
}

static int wchan_to_wake_bit(int wc) {
    if (wc == 0x100) return 1;
    if (wc >= 0x400 && wc < 0x404) return 1 << (1 + (wc - 0x400));
    if (wc >= 0x500 && wc < 0x504) return 1 << (5 + (wc - 0x500));
    if (wc >= 0x200 && wc < 0x208) return 1 << (9 + (wc - 0x200));
    if (wc >= 0x300 && wc < 0x308) return 1 << (17 + (wc - 0x300));
    return 0;
}

void proc_wake_chan(int wchan) {
    if (wchan == 0) return;
    int en = peek(MMIO_INT_ENABLE);
    if (en) poke(MMIO_INT_ENABLE, 0);
    int sm = peek(0x0008), st = g_win_tile[SCRATCH_WIN], so = g_win_off[SCRATCH_WIN];
    if (proc_use_shram()) vmm_map_win(SCRATCH_WIN, TILE_SHRAM, PCB_SHRAM_BASE);
    int i;
    for (i = 0; i <= g_proc_high_pid; i++) {
        if (pcb_rd_raw(i, PCB_STATE) == PROC_BLOCKED && pcb_rd_raw(i, PCB_WCHAN) == wchan) {
            pcb_wr_raw(i, PCB_STATE, PROC_RUNNABLE);
            pcb_wr_raw(i, PCB_WCHAN, 0);
            pcb_wr_raw(i, PCB_WAIT, 0);
        }
    }
    if (proc_use_shram()) { vmm_map_win(SCRATCH_WIN, st, so); poke(0x0008, sm); }
    if (en) poke(MMIO_INT_ENABLE, 1);
}

static int spawn_task(const char *name, int entry_addr, int prio, int sh_off, int thread_ts) {
    int maxp = proc_max();
    int en = peek(MMIO_INT_ENABLE);
    if (en) poke(MMIO_INT_ENABLE, 0);
    int sm = peek(0x0008), st = g_win_tile[SCRATCH_WIN], so = g_win_off[SCRATCH_WIN];
    if (proc_use_shram()) vmm_map_win(SCRATCH_WIN, TILE_SHRAM, PCB_SHRAM_BASE);

    int pid = -1, p;
    for (p = 1; p < maxp; p++) {
        if (pcb_rd_raw(p, PCB_STATE) == 0) { pid = p; break; }
    }
    if (pid > 0) {
        int sp_top, stk_off = 0;
        if (proc_use_shram()) {
            stk_off = proc_stk_sh_off(pid);
            sp_top  = proc_stk_top_vaddr(pid);
        } else {
            sp_top = (int)g_lram_stacks + (pid - 1) * LRAM_STK_WORDS + (LRAM_STK_WORDS - 4);
        }
        pcb_set_name_raw(pid, name);
        pcb_wr_raw(pid, PCB_IP,      entry_addr);
        pcb_wr_raw(pid, PCB_RP,      fn_addr(proc_exit_current));
        pcb_wr_raw(pid, PCB_SP,      sp_top);
        pcb_wr_raw(pid, PCB_FP,      sp_top);
        pcb_wr_raw(pid, PCB_RA,      0);
        pcb_wr_raw(pid, PCB_RB,      0);
        pcb_wr_raw(pid, PCB_RC,      0);
        pcb_wr_raw(pid, PCB_ALUA,    0);
        pcb_wr_raw(pid, PCB_ALUB,    0);
        pcb_wr_raw(pid, PCB_TICKS,   0);
        pcb_wr_raw(pid, PCB_PRIO,    prio);
        pcb_wr_raw(pid, PCB_SLICE,   prio_quantum(prio));
        pcb_wr_raw(pid, PCB_WAIT,    0);
        pcb_wr_raw(pid, PCB_SH_OFF,  sh_off);
        pcb_wr_raw(pid, PCB_STK_OFF, stk_off);
        pcb_wr_raw(pid, PCB_WINB_OFF, 0);
        pcb_wr_raw(pid, PCB_EXIT_FP, 0);
        pcb_wr_raw(pid, PCB_SIG_PEND, 0);
        pcb_wr_raw(pid, PCB_SIG_MASK, 0);
        pcb_wr_raw(pid, PCB_SIG_IGN, 0);
        pcb_wr_raw(pid, PCB_PGID, g_cur_pid);
        pcb_wr_raw(pid, PCB_WCHAN, 0);
        pcb_wr_raw(pid, PCB_EXIT_SIG, 0);
        pcb_wr_raw(pid, PCB_PPID,    g_cur_pid);
        pcb_wr_raw(pid, PCB_THREAD_TS, thread_ts);
        pcb_wr_raw(pid, PCB_WAKE,    0);
        pcb_wr_raw(pid, PCB_STK_TOP, sp_top);
        pcb_wr_raw(pid, PCB_STATE, thread_ts ? PROC_QUEUED : PROC_RUNNABLE);
        if (pid > g_proc_high_pid) g_proc_high_pid = pid;
    }

    if (proc_use_shram()) { vmm_map_win(SCRATCH_WIN, st, so); poke(0x0008, sm); }
    if (en) poke(MMIO_INT_ENABLE, 1);
    return pid;
}

int proc_spawn_ex(const char *name, int entry_addr, int prio, int sh_off) {
    return spawn_task(name, entry_addr, prio, sh_off, 0);
}

int proc_spawn_thread(const char *name, int entry_addr, int task_slot) {
    return spawn_task(name, entry_addr, PRIO_NORMAL, g_win_off[USER_WIN_A], task_slot + 1);
}

int proc_thread_slot(int pid) {
    return pcb_rd(pid, PCB_THREAD_TS) - 1;
}

/* The console shell is already a scheduled process. Only start and join
 * worker threads belonging to this caller, leaving init and peers intact. */
static int thread_group(int start) {
    int en = peek(MMIO_INT_ENABLE);
    if (en) poke(MMIO_INT_ENABLE, 0);
    int sm = peek(0x0008), st = g_win_tile[SCRATCH_WIN], so = g_win_off[SCRATCH_WIN];
    if (proc_use_shram()) vmm_map_win(SCRATCH_WIN, TILE_SHRAM, PCB_SHRAM_BASE);
    int count = 0, i;
    for (i = 1; i <= g_proc_high_pid; i++) {
        int state = pcb_rd_raw(i, PCB_STATE);
        if (state == PROC_FREE || state == PROC_ZOMBIE ||
            !pcb_rd_raw(i, PCB_THREAD_TS) || pcb_rd_raw(i, PCB_PPID) != g_cur_pid) continue;
        if (start && state == PROC_QUEUED) pcb_wr_raw(i, PCB_STATE, PROC_RUNNABLE);
        count++;
    }
    if (proc_use_shram()) { vmm_map_win(SCRATCH_WIN, st, so); poke(0x0008, sm); }
    if (en) poke(MMIO_INT_ENABLE, 1);
    return count;
}

int proc_spawn_prio(const char *name, int entry_addr, int prio) {
    return proc_spawn_ex(name, entry_addr, prio, 0);
}

int proc_spawn(const char *name, int entry_addr) {
    return proc_spawn_ex(name, entry_addr, PRIO_NORMAL, 0);
}

void sched_tick(void) {
    int sm = peek(0x0008), st = g_win_tile[SCRATCH_WIN], so = g_win_off[SCRATCH_WIN];
    if (proc_use_shram()) vmm_map_win(SCRATCH_WIN, TILE_SHRAM, PCB_SHRAM_BASE);

    int cur = g_cur_pid;
    pcb_wr_raw(cur, PCB_IP,   g_isr_ip);
    pcb_wr_raw(cur, PCB_RP,   g_isr_rp);
    pcb_wr_raw(cur, PCB_SP,   g_isr_sp);
    pcb_wr_raw(cur, PCB_FP,   g_isr_fp);
    pcb_wr_raw(cur, PCB_RA,   g_isr_ra);
    pcb_wr_raw(cur, PCB_RB,   g_isr_rb);
    pcb_wr_raw(cur, PCB_RC,   g_isr_rc);
    pcb_wr_raw(cur, PCB_ALUA, g_isr_alua);
    pcb_wr_raw(cur, PCB_ALUB, g_isr_alub);
    pcb_wr_raw(cur, PCB_WINB_OFF, (g_win_tile[USER_WIN_B] == TILE_SHRAM) ? g_win_off[USER_WIN_B] : 0);
    pcb_wr_raw(cur, PCB_EXIT_FP, g_exit_fp_cur);
    pcb_wr_raw(cur, PCB_TICKS, pcb_rd_raw(cur, PCB_TICKS) + 1);
    g_sched_irqs++;
    int sl = pcb_rd_raw(cur, PCB_SLICE);
    if (sl > 0) pcb_wr_raw(cur, PCB_SLICE, sl - 1);

    /* Shrink high-water mark when trailing PIDs exit -> O(active_procs) scheduling! */
    while (g_proc_high_pid > 0 && pcb_rd_raw(g_proc_high_pid, PCB_STATE) == 0) {
        g_proc_high_pid--;
    }

    int span = g_proc_high_pid + 1;
    int now = hw_cycles();
    int smp_wmask = 0;
    if (peek(SMP_WAKE_MASK) != 0) {
        res_lock();
        smp_wmask = peek(SMP_WAKE_MASK);
        poke(SMP_WAKE_MASK, 0);
        res_unlock();
    }
    int i;
    for (i = 0; i < span; i++) {
        int st_i = pcb_rd_raw(i, PCB_STATE);
        int unmasked = pcb_rd_raw(i, PCB_SIG_PEND) & ~pcb_rd_raw(i, PCB_SIG_MASK);
        if (st_i == PROC_SLEEPING && (now >= pcb_rd_raw(i, PCB_WAKE) || unmasked != 0)) {
            pcb_wr_raw(i, PCB_STATE, PROC_RUNNABLE);
            pcb_wr_raw(i, PCB_WAIT, 0);
        } else if (st_i == PROC_BLOCKED &&
                   (unmasked != 0 || (smp_wmask != 0 && (smp_wmask & wchan_to_wake_bit(pcb_rd_raw(i, PCB_WCHAN)))))) {
            pcb_wr_raw(i, PCB_STATE, PROC_RUNNABLE);
            pcb_wr_raw(i, PCB_WCHAN, 0);
            pcb_wr_raw(i, PCB_WAIT, 0);
        } else if (i != cur && st_i == PROC_RUNNABLE) {
            pcb_wr_raw(i, PCB_WAIT, pcb_rd_raw(i, PCB_WAIT) + 1);
        }
    }

    int next = cur;
    if (pcb_rd_raw(cur, PCB_STATE) != PROC_RUNNABLE || pcb_rd_raw(cur, PCB_SLICE) <= 0) {
        int best_eff = 99, tries, cand = cur;
        int found = 0;
        for (tries = 0; tries < span; tries++) {
            cand++;
            if (cand >= span) cand = 0;
            if (pcb_rd_raw(cand, PCB_STATE) != PROC_RUNNABLE) continue;
            int eff = pcb_rd_raw(cand, PCB_PRIO);
            /* Age through every priority level, including LOW -> HIGH.
             * A permanently runnable HIGH task must not starve init. */
            int waited = pcb_rd_raw(cand, PCB_WAIT);
            if (waited >= 16) eff = PRIO_HIGH;
            else if (waited >= 8 && eff > PRIO_HIGH) eff--;
            if (eff < best_eff) { best_eff = eff; next = cand; found = 1; }
        }
        if (!found && pcb_rd_raw(cur, PCB_STATE) != PROC_RUNNABLE) {
            int s0 = pcb_rd_raw(0, PCB_STATE);
            if (s0 != PROC_FREE && s0 != PROC_STOPPED) next = 0;
        }
        pcb_wr_raw(next, PCB_SLICE, prio_quantum(pcb_rd_raw(next, PCB_PRIO)));
        pcb_wr_raw(next, PCB_WAIT, 0);
    }

    int next_sh   = pcb_rd_raw(next, PCB_SH_OFF);
    int next_winb = pcb_rd_raw(next, PCB_WINB_OFF);
    if (next != cur) {
        g_sched_switches++;
        g_cur_pid = next;
    }

    g_isr_ip   = pcb_rd_raw(g_cur_pid, PCB_IP);
    g_isr_rp   = pcb_rd_raw(g_cur_pid, PCB_RP);
    g_isr_sp   = pcb_rd_raw(g_cur_pid, PCB_SP);
    g_isr_fp   = pcb_rd_raw(g_cur_pid, PCB_FP);
    g_isr_ra   = pcb_rd_raw(g_cur_pid, PCB_RA);
    g_isr_rb   = pcb_rd_raw(g_cur_pid, PCB_RB);
    g_isr_rc   = pcb_rd_raw(g_cur_pid, PCB_RC);
    g_isr_alua = pcb_rd_raw(g_cur_pid, PCB_ALUA);
    g_isr_alub = pcb_rd_raw(g_cur_pid, PCB_ALUB);

    if (next != cur) {
        g_exit_fp_cur = pcb_rd_raw(next, PCB_EXIT_FP);
        if (next_sh   != 0) vmm_map_win(USER_WIN_A, TILE_SHRAM, next_sh);
        if (next_winb != 0) vmm_map_win(USER_WIN_B, TILE_SHRAM, next_winb);
    }
    if (proc_use_shram()) { vmm_map_win(SCRATCH_WIN, st, so); poke(0x0008, sm); }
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

    int active = g_preempt_active;
    int old_period = peek(MMIO_INT_PERIOD);
    if (!thread_group(1)) return;
    if (active) {
        if (period > 0) poke(MMIO_INT_PERIOD, period);
    } else {
        proc_set_sh_off(0, g_win_off[USER_WIN_A]);
        proc_preempt_start(period > 0 ? period : 4000);
    }
    do { proc_yield(); } while (thread_group(0));
    if (active) {
        poke(MMIO_INT_PERIOD, old_period);
    } else {
        proc_preempt_stop();
        proc_set_sh_off(0, 0);
    }
}

void proc_preempt_start(int period) {
    if (g_preempt_active) return;
    g_cur_pid = 0;
    pcb_wr(0, PCB_STATE, 1);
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
