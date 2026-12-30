#ifndef MAYNIX_LIBC_SIGNAL_H
#define MAYNIX_LIBC_SIGNAL_H

#include "unistd.h"

#define SIGHUP   1
#define SIGINT   2
#define SIGQUIT  3
#define SIGKILL  9
#define SIGUSR1  10
#define SIGUSR2  12
#define SIGPIPE  13
#define SIGTERM  15
#define SIGCHLD  17
#define SIGCONT  18
#define SIGSTOP  19
#define NSIG     24

#define SIG_DFL  0
#define SIG_IGN  1

int signal(int sig, int handler);
int sigprocmask(int how, int mask);

#endif
