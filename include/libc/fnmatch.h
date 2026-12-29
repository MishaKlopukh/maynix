#ifndef MAYNIX_LIBC_FNMATCH_H
#define MAYNIX_LIBC_FNMATCH_H

#define FNM_NOMATCH   1
#define FNM_NOESCAPE  1
#define FNM_PATHNAME  2
#define FNM_PERIOD    4

int fnmatch(const char *pattern, const char *string, int flags);

#endif
