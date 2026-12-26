#ifndef MAYNIX_KERNEL_SYSCALL_H
#define MAYNIX_KERNEL_SYSCALL_H

#include "../include/maynix/hw.h"
#include "../include/maynix/syscall.h"
#include "../include/maynix/exec.h"
#include "fs.h"

extern int g_exec_buf[768];

void ksys_init(void);
void ksys_reset_stdio(void);
int  ksys_read_fd(int fd, char *buf, int len);
int  ksys_write_fd(int fd, const char *buf, int len);
int  ksys_dispatch(int num, int a0, int a1, int a2);
int  mexe_exec(int ino, int *out_rc);
int  mexe_exec_argv(int ino, int argc, char **argv, int *out_rc);

#endif
