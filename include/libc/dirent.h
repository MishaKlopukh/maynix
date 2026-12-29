#ifndef MAYNIX_LIBC_DIRENT_H
#define MAYNIX_LIBC_DIRENT_H

#include "../maynix/syscall.h"

struct dirent {
    int d_ino;
    int d_type;
    int d_size;
    char d_name[24];
};

typedef struct {
    char path[128];
    int idx;
    struct dirent cur;
} DIR;

DIR *opendir(const char *path);
struct dirent *readdir(DIR *dir);
int closedir(DIR *dir);

#endif
