#ifndef MAYNIX_LIBC_UNISTD_H
#define MAYNIX_LIBC_UNISTD_H

#include "../maynix/syscall.h"
#include "../maynix/hwinfo.h"

int   u_syscall(int num, int a0, int a1, int a2);
int   u_open(const char *path, int flags);
int   u_close(int fd);
int   u_read(int fd, char *buf, int len);
int   u_write(int fd, const char *buf, int len);
int   u_lseek(int fd, int off, int whence);
int   u_dup(int oldfd);
int   u_dup2(int oldfd, int newfd);
int   u_pipe(int *fds);
int   u_unlink(const char *path);
int   u_mkdir(const char *path);
int   u_chdir(const char *path);
int   u_rename(const char *oldp, const char *newp);
int   u_stat(const char *path, mstat_t *st);
int   u_readdir(const char *dir, int idx, char *name_out, mstat_t *st_out);
int   u_getcwd(char *buf, int cap);
int   u_getpid(void);
int   u_ticks(void);
void  u_sleep_cyc(int cycles);
int   u_sync(void);
int   u_bank_alloc(void);
int   u_bank_free(int b);
int   u_bank_map(int slot, int b);
int   u_sdiv(int a, int b);
int   u_smod(int a, int b);
int   u_hwinfo(hwinfo_t *info);
int   u_res_req(int kind);
void  u_res_rel(int kind, int unit_idx);
int   u_argc(void);
char *u_argv(int i);

#endif
