#ifndef MAYNIX_DEBUG_H
#define MAYNIX_DEBUG_H

/* Native foreground debugging ABI. Registers are saved by the interrupt
 * entry stub, before any C code executes. The monitor owns its own stack. */
#define DEBUG_EXEC  0
#define DEBUG_READ  1
#define DEBUG_WRITE 2
#define DEBUG_RESUME 0
#define DEBUG_QUIT   1
#define DEBUG_BREAK32 0x8003C001
#define DEBUG_BREAK64 0x8000003C00000001
#ifdef __MAYN64__
#define DEBUG_BREAK DEBUG_BREAK64
#define DEBUG_BITS 64
#else
#define DEBUG_BREAK DEBUG_BREAK32
#define DEBUG_BITS 32
#endif

typedef struct {
    int regs[7]; /* IP, RP, SP, FP, RA, RB, RC */
    int alua, alub, status;
    int code[3]; /* executable displaced instruction + software interrupt */
    int next_ip;
    int base, words, capacity, syscall_entry;
    int faulted, bad_addr;
} debug_frame_t;

typedef struct {
    const char *path;
    char **argv;
    int (*monitor)(debug_frame_t *);
    int stack_top;
} debug_request_t;
#endif
