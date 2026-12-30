/* Native breakpoint transport. No guest CPU, memory image or syscall bridge. */
#include "debug.h"
#include "proc.h"
#include "vmm.h"
#include "syscall.h"

int g_debug_active;
debug_frame_t g_debug_frame;
int g_debug_monitor, g_debug_stack, g_debug_action, g_debug_status;
int g_debug_faulted, g_debug_bad_addr;
int g_debug_mux, g_debug_portal;
static int armed, loaded;
static int monitor_tile[3], monitor_off[3], target_tile[3], target_off[3];
static int saved_vec, saved_enable, saved_period;

static void maps(int *tile, int *off) {
    for (int i = 0; i < 3; i++) vmm_map_win(USER_WIN_A + i, tile[i], off[i]);
}

void kdebug_to_monitor(void) {
    g_debug_frame.faulted = g_debug_faulted;
    g_debug_frame.bad_addr = g_debug_bad_addr;
    for (int i = 0; i < 3; i++) {
        target_tile[i] = g_win_tile[USER_WIN_A + i];
        target_off[i] = g_win_off[USER_WIN_A + i];
    }
    maps(monitor_tile, monitor_off);
}

void kdebug_abort(void) { ksys_dispatch(SYS_EXIT, 130, 0, 0); }

void kdebug_to_target(void) {
    if (g_debug_action == DEBUG_QUIT) g_debug_frame.regs[0] = fn_addr(kdebug_abort);
    maps(target_tile, target_off);
    g_debug_status = 2 - g_debug_frame.status;
    g_debug_faulted = 0;
}

/* Register saves/restores use explicit fixed offsets in debug_frame_t. The
 * existing scheduler ISR stack is used only for kernel map-switch helpers. */
int kdebug_loaded(int entry, int words, int capacity) {
    asm("    JMP _mdb_stub_end");
    asm("_mdb_fault:");
    asm("    #RP ~> _g_g_debug_frame + 1");
    asm("    #0x3F ~> _g_g_debug_bad_addr");
    asm("    1 ~> _g_g_debug_faulted");
    asm("    JMP _mdb_saved_rp");
    asm("_mdb_trap:");
    asm("    #RP ~> _g_g_debug_frame + 1");
    asm("_mdb_saved_rp:");
    asm("    #SP ~> _g_g_debug_frame + 2");
    asm("    #FP ~> _g_g_debug_frame + 3");
    asm("    #RA ~> _g_g_debug_frame + 4");
    asm("    #RB ~> _g_g_debug_frame + 5");
    asm("    #RC ~> _g_g_debug_frame + 6");
    asm("    #ALU_A ~> _g_g_debug_frame + 7");
    asm("    #ALU_B ~> _g_g_debug_frame + 8");
    asm("    #0x12 ~> _g_g_debug_frame + 9");
    asm("    #0x3D ~> _g_g_debug_frame");
    asm("    #0x8 ~> _g_g_debug_mux");
    asm("    #0xE ~> _g_g_debug_portal");
    asm("    1 ~> 0x3A");
    asm("    _g_g_isr_stack + 60 ~> SP");
    asm("    CALL fn_kdebug_to_monitor");
    asm("    #_g_g_debug_stack ~> SP");
    asm("    PUSH _g_g_debug_frame");
    asm("    #_g_g_debug_monitor ~> IP");
    asm("    #RA ~> _g_g_debug_action");
    asm("    _g_g_isr_stack + 60 ~> SP");
    asm("    CALL fn_kdebug_to_target");
    asm("    1 ~> 0x3A");
    /* Restore ALU status using an operation with the required zero flag. */
    asm("    0 ~> ALU_A");
    asm("    #_g_g_debug_status ~> ALU_B");
    asm("    #0x14 ~> RC");
    asm("    #_g_g_debug_frame + 7 ~> ALU_A");
    asm("    #_g_g_debug_frame + 8 ~> ALU_B");
    asm("    #_g_g_debug_frame + 1 ~> RP");
    asm("    #_g_g_debug_frame + 2 ~> SP");
    asm("    #_g_g_debug_frame + 3 ~> FP");
    asm("    #_g_g_debug_frame + 4 ~> RA");
    asm("    #_g_g_debug_frame + 5 ~> RB");
    asm("    #_g_g_debug_frame + 6 ~> RC");
    asm("    #_g_g_debug_mux ~> 0x8");
    asm("    #_g_g_debug_portal ~> 0xE");
    asm("    #_g_g_debug_frame ~> 0x3E");
    asm("_mdb_stub_end:");
    if (!armed) return 0;
    armed = 0; loaded = 1;
    g_debug_frame.base = MEXE_SHRAM_BASE;
    g_debug_frame.words = words;
    g_debug_frame.capacity = capacity;
    g_debug_frame.syscall_entry = peek(MAYNIX_ABI_SYS_ADDR);
    /* Keep the entry word for the monitor's initial breakpoint restoration. */
    g_debug_frame.next_ip = peek(entry);
    poke(entry, DEBUG_BREAK);
    saved_vec = peek(MMIO_INT_VEC); saved_enable = peek(MMIO_INT_ENABLE);
    saved_period = peek(MMIO_INT_PERIOD);
    poke(MMIO_INT_ENABLE, 0); poke(MMIO_INT_PERIOD, 0);
    poke(MMIO_INT_PEND, 1);
    asm("    _mdb_trap ~> 0x38");
    asm("    _mdb_fault ~> 0x3F");
    poke(MMIO_INT_ENABLE, 1);
    return 1;
}

void kdebug_done(void) {
    if (!loaded) return;
    poke(MMIO_INT_ENABLE, 0); poke(MMIO_INT_PEND, 1);
    poke(MMIO_INT_VEC, saved_vec); poke(MMIO_INT_PERIOD, saved_period);
    poke(MMIO_FAULT_VEC, g_fault_handler);
    poke(MMIO_INT_ENABLE, saved_enable);
    loaded = 0;
}

int kdebug_control(int op, int a1, int a2) {
    if (op == DEBUG_EXEC) {
        if (g_debug_active || g_preempt_active || hw_core_id() != 0) return -16;
        debug_request_t *r = (debug_request_t *)a1;
        if (!r || !r->monitor || !r->stack_top) return -22;
        g_debug_monitor = (int)r->monitor; g_debug_stack = r->stack_top;
        for (int i = 0; i < 3; i++) {
            monitor_tile[i] = g_win_tile[USER_WIN_A + i];
            monitor_off[i] = g_win_off[USER_WIN_A + i];
        }
        g_debug_active = 1; armed = 1;
        int rc = ksys_debug_spawn(r->path, r->argv);
        kdebug_done(); armed = 0; g_debug_active = 0;
        return rc;
    }
    if (!loaded || !g_debug_active || (op != DEBUG_READ && op != DEBUG_WRITE)) return -1;
    int addr = a1, value, ptr = 0;
    int win = addr / WIN_SIZE - 6;
    int sm = peek(8), tile = g_win_tile[SCRATCH_WIN], off = g_win_off[SCRATCH_WIN];
    if (win >= 0 && win < 3 && target_tile[win] == TILE_SHRAM) {
        int offset = addr - (win + 6) * WIN_SIZE;
        if (win == 0 && offset >= g_debug_frame.capacity) return -1;
        if (offset < 0 || target_off[win] + offset >= g_hw.shram_words) return -1;
        vmm_map_win(SCRATCH_WIN, TILE_SHRAM, target_off[win]);
        ptr = SCRATCH_BASE + offset;
    } else if (addr >= g_debug_frame.regs[2] && addr < 0xFFF0 && addr >= 0xF800) ptr = addr;
    if (!ptr) return -1;
    if (op == DEBUG_WRITE) { poke(ptr, a2); value = 0; }
    else value = peek(ptr);
    vmm_map_win(SCRATCH_WIN, tile, off); poke(8, sm);
    if (op == DEBUG_READ) *(int *)a2 = value;
    return 0;
}
