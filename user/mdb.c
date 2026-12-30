/* Native MAYNIX debugger. Breakpoints use the CPU's software interrupt.
 * Displaced stepping executes a relocated transfer on the real CPU. */
#include "../include/maynix/debug.h"
#include "../include/libc/stdio.h"
#include "../include/libc/stdlib.h"
#include "../include/libc/string.h"
#include "../include/libc/wait.h"

#define MAX_BREAK 16
static debug_frame_t *frame;
static int bp[MAX_BREAK], saved[MAX_BREAK], enabled[MAX_BREAK], patched[MAX_BREAK];
static int initial = 1, displaced, original_ip, original_size, branch;
static int remaining, auto_continue, waiting_syscall, syscall_return, syscall_word, exit_ip;
static const char *names[8] = {"ip", "rp", "sp", "fp", "ra", "rb", "rc", "sw"};

typedef struct { int size, drs, srs, lit, dst, src; } instruction;
static void hex(int v) { u_puts("0x"); u_puthex(v, DEBUG_BITS / 4); }
static int read_word(int addr, int *out) { return syscall(SYS_DEBUG, DEBUG_READ, addr, (int)out) == 0; }
static int write_word(int addr, int value) { return syscall(SYS_DEBUG, DEBUG_WRITE, addr, value) == 0; }
static int regval(int n) { return n == 7 ? frame->regs[frame->regs[6] ? 4 : 5] : frame->regs[n]; }
static int sext(int v, int bits) { int shift = DEBUG_BITS - bits; return (v << shift) >> shift; }
static int in_image(int addr) { return addr >= frame->base && addr - frame->base < frame->words; }
static int decode(int pc, instruction *in) {
    int w;
    if (!in_image(pc) || !read_word(pc, &w)) return 0;
    in->size = ((w >> (DEBUG_BITS - 1)) & 1) ? 1 : 2;
    in->drs = (w >> (DEBUG_BITS - 4)) & 7;
    in->srs = (w >> (DEBUG_BITS - 7)) & 7;
    in->lit = (w >> (DEBUG_BITS - 8)) & 1;
    if (in->size == 1) {
#ifdef __MAYN64__
        in->dst = (w >> 32) & 0xFFFFFF;
        in->src = w & 0xFFFFFFFF;
        if (in->drs) in->dst = sext(in->dst, 24);
        if (in->srs || !in->lit) in->src = sext(in->src, 32);
#else
        in->dst = (w >> 12) & 0xFFF;
        in->src = w & 0xFFF;
        if (in->drs) in->dst = sext(in->dst, 12);
        if (in->srs || !in->lit) in->src = sext(in->src, 12);
#endif
    } else {
        if (!in_image(pc + 1) || !read_word(pc + 1, &in->src)) return 0;
        in->dst = sext(w, DEBUG_BITS - 8);
    }
    return 1;
}
static void operand(int relative, int value) {
    if (relative) { u_puts(names[(~relative) & 7]); u_putc('+'); u_putint(value); }
    else hex(value);
}
static int disassemble(int pc) {
    instruction in;
    if (!decode(pc, &in)) { u_puts("mdb: outside executable\n"); return 0; }
    hex(pc); u_puts(in.size == 1 ? "  SWI " : "  DWI ");
    if (in.lit) u_putc('#');
    operand(in.srs, in.src); u_puts(" ~> "); operand(in.drs, in.dst); u_putc('\n');
    return in.size;
}
static void unpatch(void) {
    for (int i = 0; i < MAX_BREAK; i++) if (patched[i]) {
        write_word(bp[i], saved[i]); patched[i] = 0;
    }
}
static void patch(void) {
    for (int i = 0; i < MAX_BREAK; i++) if (enabled[i]) {
        if (read_word(bp[i], &saved[i]) && write_word(bp[i], DEBUG_BREAK)) patched[i] = 1;
    }
}

/* Preserve the original instruction's effective addresses. The CPU performs
 * the actual read/ALU/device access and write. An IP destination writes the
 * result to next_ip; the trap then installs IP/RP atomically on resume. This
 * handles self branches without predicting or reading peripheral operands. */
static int step_instruction(void) {
    instruction in;
    original_ip = frame->regs[0];
    if (!decode(original_ip, &in)) return 0;
    original_size = in.size;
    int src = in.src, dst = in.dst;
    if (in.srs) src += frame->regs[(~in.srs) & 7];
    if (in.drs) dst += frame->regs[(~in.drs) & 7];
    if (in.lit && src == 0) { src = original_ip; in.lit = 0; }
    /* Debugger interrupt control must stay live while the tracee executes. */
    if (dst >= 0x38 && dst <= 0x3F) {
        u_puts("mdb: cannot step interrupt-controller writes\n"); return 0;
    }
    branch = dst == 0;
    int drs = in.drs;
    dst = in.dst;
    if (drs == 7) dst += original_ip - (int)frame->code;
    if (branch) { dst = (int)&frame->next_ip; drs = 0; }
    unsigned int mask = (unsigned int)-1 >> 8;
    frame->code[0] = (drs << (DEBUG_BITS - 4)) | (in.lit << (DEBUG_BITS - 8)) | (dst & mask);
    frame->code[1] = src;
    frame->code[2] = DEBUG_BREAK;
    frame->regs[0] = (int)frame->code;
    displaced = 1;
    return 1;
}
static int number(const char *s, int *out) {
    int sign = 1, base = 10, offset = 0, any = 0;
    unsigned int v = 0;
    for (int i = 0; i < 8; i++) if (!strcmp(s, names[i])) { *out = regval(i); return 1; }
    if (*s == '+') { offset = frame->base; s++; }
    else if (*s == '-') { sign = -1; s++; }
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) { base = 16; s += 2; }
    while (*s) {
        int d = *s >= '0' && *s <= '9' ? *s - '0' :
                *s >= 'a' && *s <= 'f' ? *s - 'a' + 10 :
                *s >= 'A' && *s <= 'F' ? *s - 'A' + 10 : -1;
        if (d < 0 || d >= base) return 0;
        v = v * base + d; any = 1; s++;
    }
    *out = offset + (sign == 1 ? v : 0 - v);
    return any;
}
static void help(void) {
    u_puts("s [count]       single step native instructions\nc               continue native execution\n");
    u_puts("b address       breakpoint (16 slots)\nd slot          delete breakpoint\nbl              list breakpoints\n");
    u_puts("r               CPU registers\nset reg value   edit CPU register\nx address [n]   examine target words\n");
    u_puts("w address value write target word\nu [address] [n] disassemble\nq               terminate target and quit\n");
    u_puts("Numbers: decimal, 0xhex, +image offset, or register name.\n");
}
static int monitor(debug_frame_t *f) {
    frame = f;
    if (initial) {
        initial = 0;
        frame->regs[0]--;
        write_word(frame->regs[0], frame->next_ip);
        exit_ip = frame->regs[1];
        u_puts("mdb: native MAYN"); u_putint(DEBUG_BITS);
        u_puts(" base="); hex(frame->base); u_putc('\n');
    } else if (frame->faulted) {
        if (waiting_syscall) write_word(syscall_return, syscall_word);
        if (displaced) frame->regs[0] = original_ip;
        displaced = 0; waiting_syscall = 0; auto_continue = 0; remaining = 0;
        unpatch();
        u_puts("stopped on fault: address "); hex(frame->bad_addr); u_putc('\n');
    } else if (displaced || waiting_syscall) {
        if (displaced) {
            displaced = 0;
            frame->regs[0] = branch ? frame->next_ip : original_ip + original_size;
            if (branch) frame->regs[1] = original_ip + original_size;
            if (frame->regs[0] == exit_ip) return DEBUG_RESUME;
            if (frame->regs[0] == frame->syscall_entry) {
                syscall_return = frame->regs[1];
                if (!read_word(syscall_return, &syscall_word) || !write_word(syscall_return, DEBUG_BREAK)) return DEBUG_QUIT;
                waiting_syscall = 1;
                return DEBUG_RESUME;
            }
        } else {
            waiting_syscall = 0;
            frame->regs[0] = syscall_return;
            write_word(syscall_return, syscall_word);
        }
        if (auto_continue) { auto_continue = 0; patch(); return DEBUG_RESUME; }
        if (--remaining > 0 && step_instruction()) return DEBUG_RESUME;
    } else {
        frame->regs[0]--;
        unpatch();
        u_puts("hit breakpoint at "); hex(frame->regs[0]); u_putc('\n');
    }
    disassemble(frame->regs[0]);
    char line[160], *args[4];
    for (;;) {
        u_puts("(mdb) ");
        int len = 0, c, overflow = 0;
        while ((c = u_getc()) >= 0 && c != '\n' && c != '\r') {
            if (c == 8 || c == 127) { if (len) len--; }
            else if (len < 159) line[len++] = c;
            else overflow = 1;
        }
        if (c < 0 && len == 0) return DEBUG_QUIT;
        line[len] = 0;
        if (overflow) { u_puts("mdb: command too long\n"); continue; }
        int ac = 0, pos = 0;
        while (line[pos]) {
            while (line[pos] == ' ' || line[pos] == '\t') pos++;
            if (!line[pos]) break;
            if (ac == 4) { ac = 5; break; }
            args[ac++] = line + pos;
            while (line[pos] && line[pos] != ' ' && line[pos] != '\t') pos++;
            if (line[pos]) line[pos++] = 0;
        }
        if (!ac) continue;
        if (ac > 4) { u_puts("mdb: too many arguments\n"); continue; }
        char *cmd = args[0];
        int a = 0, b = 0;
        if (!strcmp(cmd, "q") || !strcmp(cmd, "quit")) { unpatch(); return DEBUG_QUIT; }
        if (!strcmp(cmd, "h") || !strcmp(cmd, "help")) { help(); continue; }
        if (!strcmp(cmd, "r")) {
            for (int i = 0; i < 8; i++) { u_puts(names[i]); u_puts(" = "); hex(regval(i)); u_putc('\n'); }
            continue;
        }
        if (!strcmp(cmd, "bl")) {
            for (int i = 0; i < MAX_BREAK; i++) if (enabled[i]) {
                u_putint(i); u_puts(": "); hex(bp[i]); u_putc('\n');
            }
            continue;
        }
        if (!strcmp(cmd, "set")) {
            int i;
            for (i = 0; i < 7; i++) if (ac == 3 && !strcmp(args[1], names[i])) break;
            if (i == 7 || !number(args[2], &b)) { u_puts("usage: set ip|rp|sp|fp|ra|rb|rc value\n"); continue; }
            if (i == 0 && !in_image(b)) { u_puts("mdb: IP outside executable\n"); continue; }
            frame->regs[i] = b; continue;
        }
        if (ac > 1 && !number(args[1], &a)) { u_puts("mdb: invalid number\n"); continue; }
        if (ac > 2 && !number(args[2], &b)) { u_puts("mdb: invalid number\n"); continue; }
        if (!strcmp(cmd, "b") && ac == 2) {
            int i;
            if (!in_image(a)) { u_puts("mdb: breakpoint outside executable\n"); continue; }
            for (i = 0; i < MAX_BREAK; i++) if (enabled[i] && bp[i] == a) break;
            if (i == MAX_BREAK) for (i = 0; i < MAX_BREAK; i++) if (!enabled[i]) break;
            if (i == MAX_BREAK) u_puts("mdb: breakpoint table full\n");
            else { enabled[i] = 1; bp[i] = a; u_puts("breakpoint "); u_putint(i); u_putc('\n'); }
        } else if (!strcmp(cmd, "d") && ac == 2 && a >= 0 && a < MAX_BREAK) enabled[a] = 0;
        else if (!strcmp(cmd, "c") && ac == 1) {
            int at_break = 0;
            for (int i = 0; i < MAX_BREAK; i++) if (enabled[i] && bp[i] == frame->regs[0]) at_break = 1;
            if (at_break) { auto_continue = 1; if (step_instruction()) return DEBUG_RESUME; auto_continue = 0; }
            else { patch(); return DEBUG_RESUME; }
        } else if (!strcmp(cmd, "s") && ac <= 2) {
            remaining = ac == 2 ? a : 1;
            if (remaining < 1 || remaining > 1000000) { u_puts("mdb: count must be 1..1000000\n"); continue; }
            if (step_instruction()) return DEBUG_RESUME;
        } else if ((!strcmp(cmd, "x") || !strcmp(cmd, "u")) && ac <= 3) {
            int dis = !strcmp(cmd, "u"), addr = ac > 1 ? a : frame->regs[0], count = ac > 2 ? b : 8;
            if ((!dis && ac < 2) || count < 1 || count > 256) { u_puts("mdb: address required; count must be 1..256\n"); continue; }
            for (int i = 0; i < count; i++) {
                if (dis) { int size = disassemble(addr); if (!size) break; addr += size; }
                else { int v; if (!read_word(addr, &v)) { u_puts("mdb: outside target memory\n"); break; }
                    hex(addr); u_puts(": "); hex(v); u_putc('\n'); addr++; }
            }
        } else if (!strcmp(cmd, "w") && ac == 3) {
            if (!write_word(a, b)) u_puts("mdb: outside target memory\n");
        } else u_puts("mdb: invalid command (h for help)\n");
    }
}
int main(void) {
    if (u_argc() < 2) { u_puts("usage: mdb binary [args ...]\n"); return 1; }
    int argc = u_argc() - 1;
    char **argv = malloc(argc + 1);
    int *stack = malloc(2048);
    if (!argv || !stack) { u_puts("mdb: out of memory\n"); free(argv); free(stack); return 1; }
    for (int i = 0; i < argc; i++) argv[i] = u_argv(i + 1);
    argv[argc] = 0;
    debug_request_t request;
    request.path = argv[0]; request.argv = argv; request.monitor = monitor;
    request.stack_top = (int)(stack + 2044);
    int pid = syscall(SYS_DEBUG, DEBUG_EXEC, (int)&request, 0), rc = 0;
    if (pid < 0) { u_puts("mdb: launch failed: "); u_putint(pid); u_puts(" (native foreground MEX2 required)\n"); rc = 1; }
    else { waitpid(pid, &rc, 0); u_puts("exited: "); u_putint(WEXITSTATUS(rc)); u_putc('\n'); rc = 0; }
    free(stack); free(argv); return rc;
}
