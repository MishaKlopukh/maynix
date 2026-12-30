#ifndef MAYNIX_KERNEL_DEBUG_H
#define MAYNIX_KERNEL_DEBUG_H
#include "../include/maynix/debug.h"
extern int g_debug_active;
int kdebug_control(int op, int a1, int a2);
int kdebug_loaded(int entry, int words, int capacity);
void kdebug_done(void);
int ksys_debug_spawn(const char *path, char **argv);
#endif
