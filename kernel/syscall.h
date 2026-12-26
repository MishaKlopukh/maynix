#ifndef MAYNIX_KERNEL_SYSCALL_H
#define MAYNIX_KERNEL_SYSCALL_H

#include "../include/maynix/hw.h"
#include "../include/maynix/syscall.h"
#include "../include/maynix/exec.h"
#include "fs.h"

#define MEX2_MAX_SLOTS 8

extern int  g_exec_buf[512];
extern int  g_mex2_depth;
extern int  g_mex2_pid[MEX2_MAX_SLOTS];
extern char g_mex2_name[128];

void  ksys_init(void);
void  ksys_reset_stdio(void);
int   ksys_read_fd(int fd, char *buf, int len);
int   ksys_write_fd(int fd, const char *buf, int len);
int   ksys_dispatch(int num, int a0, int a1, int a2);
int   mexe_exec(int ino, int *out_rc);
int   mexe_exec_argv(int ino, int argc, char **argv, int *out_rc);
int   mexe_slot_sh_off(int slot);
int   mexe_load_slot(int ino, int slot, int *out_entry);
void  mexe_free_slot(int slot);
void  ksys_set_argv(int argc, char **argv);

char *kenv_get(const char *name);
int   kenv_set(const char *name, const char *val, int overwrite);
int   kenv_unset(const char *name);
int   kenv_at(int idx, char *buf, int cap);

#endif
