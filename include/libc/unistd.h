#ifndef MAYNIX_LIBC_UNISTD_H
#define MAYNIX_LIBC_UNISTD_H

#include "../maynix/syscall.h"
#include "../maynix/hwinfo.h"

/* Standard POSIX system call wrappers */
int   syscall(int num, int a0, int a1, int a2);
int   open(const char *path, int flags);
int   close(int fd);
int   read(int fd, char *buf, int len);
int   write(int fd, const char *buf, int len);
int   lseek(int fd, int off, int whence);
int   dup(int oldfd);
int   dup2(int oldfd, int newfd);
int   pipe(int *fds);
int   unlink(const char *path);
int   mkdir(const char *path);
int   chdir(const char *path);
int   rename(const char *oldp, const char *newp);
int   stat(const char *path, mstat_t *st);
int   lstat(const char *path, mstat_t *st);
int   symlink(const char *target, const char *linkpath);
int   readlink(const char *path, char *buf, int cap);
int   chmod(const char *path, int mode);
int   chown(const char *path, int uid, int gid);
int   ftruncate(int fd, int length);
int   mkfifo(const char *path);
int   fsctl(int op, int a1, int a2);
int   readdir_at(const char *dir, int idx, char *name_out, mstat_t *st_out);
int   getcwd(char *buf, int cap);
int   getpid(void);
int   getuid(void);
int   setuid(int uid);
int   getgid(void);
int   setgid(int gid);
int   usleep(int cycles);
int   sched_yield(void);
int   setpriority(int pid, int prio);
int   signal(int sig, int handler);
int   sigprocmask(int how, int mask);
int   shm_open(int key);
int   shm_attach(int shm_id, int slot);
int   shm_detach(int shm_id);
int   shm_unlink(int key);
int   sync(void);
int   spawn(const char *path, char **argv, int flags);
int   waitpid(int pid, int *status, int options);
int   kill(int pid, int sig);
int   proc_info(int idx, procinfo_t *out);
int   sys_halt(void);
int   mount_fs(void);
int   isatty(int fd);
int   tty_ctl(int op, int arg);
int   openpty(int *fds);
int   pty_set_size(int fd, int cols, int rows);
int   pty_get_size(int fd);
int   pty_avail(int fd);
int   pty_eof(int fd);
void  exit(int code);

/* MAYN hardware provisioning & query extensions */
int   hwinfo(hwinfo_t *info);
int   bank_alloc(void);
int   bank_free(int b);
int   bank_map(int slot, int b);
int   res_req(int kind);
void  res_rel(int kind, int unit_idx);
int   kstat(int op, int a1, int a2);
int   dma_bank_fill(int bank_id, int words, int val);
int   dma_bank_copy(int src_bank, int dst_bank, int words);
int   fpu_op(int op, int a, int b);
int   thread_spawn(const char *name, int entry_addr);
int   thread_run(int period, int *stats_out);
int   smp_job_spawn(void *req);
int   smp_job_wait(int slot, int *out_rc_cid);
int   u_ticks(void);
/* Cryptographic entropy; fails when the platform has no entropy provider. */
int   getrandom(char *buf, int len);
int   u_sdiv(int a, int b);
int   u_smod(int a, int b);
int   u_argc(void);
char *u_argv(int i);

/* Legacy aliases */
#define u_syscall    syscall
#define u_open       open
#define u_close      close
#define u_read       read
#define u_write      write
#define u_lseek      lseek
#define u_dup        dup
#define u_dup2       dup2
#define u_pipe       pipe
#define u_unlink     unlink
#define u_mkdir      mkdir
#define u_chdir      chdir
#define u_rename     rename
#define u_stat       stat
#define u_readdir    readdir_at
#define u_getcwd     getcwd
#define u_getpid     getpid
#define u_sleep_cyc  usleep
#define u_sync       sync
#define u_hwinfo     hwinfo
#define u_bank_alloc bank_alloc
#define u_bank_free  bank_free
#define u_bank_map   bank_map
#define u_res_req    res_req
#define u_res_rel    res_rel

#endif
