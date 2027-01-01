#ifndef MAYNIX_LIBC_UNISTD_H
#define MAYNIX_LIBC_UNISTD_H

#include "../maynix/syscall.h"
#include "../maynix/hwinfo.h"

/* Static wrappers use the MAYNIX syscall ABI. */
static inline int syscall(int num, int a0, int a1, int a2) {
    /* Invoke kernel ksys_dispatch(num, a0, a1, a2) via SHRAM ABI vector */
    asm("    PUSH #FP+5");
    asm("    PUSH #FP+4");
    asm("    PUSH #FP+3");
    asm("    PUSH #FP+2");
#ifdef __MAYN64__
    asm("    #0x1000000000011 ~> IP");

#else
    asm("    #0x100011 ~> IP");
#endif
    asm("    SP+4 ~> SP");
    asm("    #FP ~> SP");
    asm("    POP FP");
    asm("    POP RP");
    asm("    RET");
    return num + a0 + a1 + a2; /* unreachable */
}

static int open(const char *path, int flags)           { return syscall(SYS_OPEN, (int)path, flags, 0); }

static int close(int fd)                               { return syscall(SYS_CLOSE, fd, 0, 0); }

static int read(int fd, char *buf, int len)             { return syscall(SYS_READ, fd, (int)buf, len); }

static int write(int fd, const char *buf, int len)     { return syscall(SYS_WRITE, fd, (int)buf, len); }

static int lseek(int fd, int off, int whence)          { return syscall(SYS_LSEEK, fd, off, whence); }

static int dup(int oldfd)                              { return syscall(SYS_DUP, oldfd, 0, 0); }

static int dup2(int oldfd, int newfd)                  { return syscall(SYS_DUP2, oldfd, newfd, 0); }

static int pipe(int *fds)                              { return syscall(SYS_PIPE, (int)fds, 0, 0); }

static int unlink(const char *path)                    { return syscall(SYS_UNLINK, (int)path, 0, 0); }

static int mkdir(const char *path)                     { return syscall(SYS_MKDIR, (int)path, 0, 0); }

static int chdir(const char *path)                     { return syscall(SYS_CHDIR, (int)path, 0, 0); }

static int rename(const char *o, const char *n)        { return syscall(SYS_RENAME, (int)o, (int)n, 0); }

static int stat(const char *path, mstat_t *st)         { return syscall(SYS_STAT, (int)path, (int)st, 0); }

static int lstat(const char *path, mstat_t *st)        { return syscall(SYS_LSTAT, (int)path, (int)st, 0); }

static int symlink(const char *target, const char *linkpath) {
    return syscall(SYS_SYMLINK, (int)target, (int)linkpath, 0);
}

static int readlink(const char *path, char *buf, int cap) {
    return syscall(SYS_READLINK, (int)path, (int)buf, cap);
}

static int chmod(const char *path, int mode)           { return syscall(SYS_CHMOD, (int)path, mode, 0); }

static int chown(const char *path, int uid, int gid)   { return syscall(SYS_CHOWN, (int)path, uid, gid); }

static int ftruncate(int fd, int length)               { return syscall(SYS_FTRUNCATE, fd, length, 0); }

static int mkfifo(const char *path)                    { return syscall(SYS_MKFIFO, (int)path, 0, 0); }

static int fsctl(int op, int a1, int a2)               { return syscall(SYS_FSCTL, op, a1, a2); }

static int readdir_at(const char *dir, int idx, char *name_out, mstat_t *st_out) {
    int pack = ((int)dir);
    if (st_out) {
        int r = syscall(SYS_READDIR, pack, idx, (int)name_out);
        if (r >= 0) {
            st_out->type = r & 7;
            st_out->size = (r >> 3) & 0xFFFF;
            st_out->ino  = (r >> 19) & 0xFFF;
        }
        return r;
    }
    return syscall(SYS_READDIR, pack, idx, (int)name_out);
}

static int getcwd(char *buf, int cap)                  { return syscall(SYS_GETCWD, (int)buf, cap, 0); }

static int getpid(void)                                { return syscall(SYS_GETPID, 0, 0, 0); }

static int getuid(void)                                { return syscall(SYS_GETUID, 0, 0, 0); }

static int setuid(int uid)                             { return syscall(SYS_SETUID, uid, 0, 0); }

static int getgid(void)                                { return syscall(SYS_GETGID, 0, 0, 0); }

static int setgid(int gid)                             { return syscall(SYS_SETGID, gid, 0, 0); }

static int usleep(int cycles) {
    return syscall(SYS_SLEEP, cycles, 0, 0);
}

static int sched_yield(void)                           { return syscall(SYS_YIELD, 0, 0, 0); }

static int setpriority(int pid, int prio)              { return syscall(SYS_NICE, pid, prio, 0); }

static int signal(int sig, int handler)                { return syscall(SYS_SIGNAL, sig, handler, 0); }

static int sigprocmask(int how, int mask)              { return syscall(SYS_SIGMASK, how, mask, 0); }

static int shm_open(int key)                           { return syscall(SYS_SHM, SHM_OP_OPEN, key, 0); }

static int shm_attach(int shm_id, int slot)            { return syscall(SYS_SHM, SHM_OP_ATTACH, shm_id, slot); }

static int shm_detach(int shm_id)                      { return syscall(SYS_SHM, SHM_OP_DETACH, shm_id, 0); }

static int shm_unlink(int key)                         { return syscall(SYS_SHM, SHM_OP_UNLINK, key, 0); }

static int sync(void)                                  { return syscall(SYS_SYNC, 0, 0, 0); }

static int spawn(const char *p, char **av, int fl)     { return syscall(SYS_SPAWN, (int)p, (int)av, fl); }

static int waitpid(int pid, int *st, int opt)          { return syscall(SYS_WAITPID, pid, (int)st, opt); }

static int kill(int pid, int sig)                      { return syscall(SYS_KILL, pid, sig, 0); }

static int proc_info(int idx, procinfo_t *out)         { return syscall(SYS_PROC_INFO, idx, (int)out, 0); }

static int sys_halt(void)                              { return syscall(SYS_HALT, 0, 0, 0); }

static int mount_fs(void)                              { return syscall(SYS_MOUNT, 0, 0, 0); }

static int isatty(int fd)                              { return syscall(SYS_ISATTY, fd, 0, 0); }

static int tty_ctl(int op, int arg)                    { return syscall(SYS_TTY_CTL, op, arg, 0); }

static int openpty(int *fds)                           { return syscall(SYS_PTY, PTY_OP_OPEN, (int)fds, 0); }

static int pty_set_size(int fd, int cols, int rows) {
    return syscall(SYS_PTY, PTY_OP_SET_SZ, fd, ((rows & 0xFFFF) << 16) | (cols & 0xFFFF));
}

static int pty_get_size(int fd)                        { return syscall(SYS_PTY, PTY_OP_GET_SZ, fd, 0); }

static int pty_avail(int fd)                           { return syscall(SYS_PTY, PTY_OP_AVAIL, fd, 0); }

static int pty_eof(int fd)                             { return syscall(SYS_PTY, PTY_OP_EOF, fd, 0); }

static void exit(int code)                             { syscall(SYS_EXIT, code, 0, 0); }

static int hwinfo(hwinfo_t *info)                      { return syscall(SYS_SYSINFO, (int)info, 0, 0); }

static int bank_alloc(void)                            { return syscall(SYS_BANK_ALLOC, 0, 0, 0); }

static int bank_free(int b)                            { return syscall(SYS_BANK_FREE, b, 0, 0); }

static int bank_map(int slot, int b)                   { return syscall(SYS_BANK_MAP, slot, b, 0); }

static int res_req(int class_id, int caps)             { return syscall(SYS_RES_REQ, class_id, caps, 0); }

static int res_rel(int tile)                           { return syscall(SYS_RES_REL, tile, 0, 0); }

static int res_list(hw_resource_t *dst, int capacity)   { return syscall(SYS_RES_LIST, (int)dst, capacity, 0); }

static int kstat(int op, int a1, int a2)               { return syscall(SYS_KSTAT, op, a1, a2); }

static int dma_bank_fill(int bank_id, int words, int val) {
    return syscall(SYS_DMA, DMA_OP_BANK_FILL, ((bank_id & 0xFFFF) << 16) | (words & 0xFFFF), val);
}

static int dma_bank_copy(int src_bank, int dst_bank, int words) {
    return syscall(SYS_DMA, DMA_OP_BANK_COPY, ((dst_bank & 0xFFFF) << 16) | (words & 0xFFFF), src_bank);
}

static int fpu_op(int op, int a, int b)                { return syscall(SYS_FPU, op, a, b); }

static int thread_spawn(const char *name, int entry_addr) {
    return syscall(SYS_THREAD, THREAD_OP_SPAWN, (int)name, entry_addr);
}

static int thread_run(int period, int *stats_out) {
    return syscall(SYS_THREAD, THREAD_OP_RUN, period, (int)stats_out);
}

static int smp_job_spawn(void *req)                    { return syscall(SYS_SMP_JOB, SMP_JOB_SPAWN, (int)req, 0); }

static int smp_job_wait(int slot, int *out_rc_cid)     { return syscall(SYS_SMP_JOB, SMP_JOB_WAIT, slot, (int)out_rc_cid); }

static int u_ticks(void)                               { return syscall(SYS_TICKS, 0, 0, 0); }

static int getrandom(char *buf, int len) {
    return syscall(SYS_GETRANDOM, (int)buf, len, 0);
}

static int u_sdiv(int a, int b)                        { return syscall(SYS_SDIV, a, b, 0); }

static int u_smod(int a, int b)                        { return syscall(SYS_SMOD, a, b, 0); }

static int u_argc(void)                                { return syscall(SYS_ARGC, 0, 0, 0); }

static char *u_argv(int i)                             { return (char *)syscall(SYS_ARGV, i, 0, 0); }

#endif
