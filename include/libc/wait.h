#ifndef MAYNIX_LIBC_WAIT_H
#define MAYNIX_LIBC_WAIT_H

#include "unistd.h"

#define WIFEXITED(s)    (((s) & 0x7F) == 0)
#define WEXITSTATUS(s)  (((s) >> 8) & 0xFF)
#define WIFSIGNALED(s)  (((s) & 0x7F) != 0)
#define WTERMSIG(s)     ((s) & 0x7F)

int wait(int *status);

#endif
