/*
 * stddef.h — Standard definitions for MAYN32/MAYN64
 */
#ifndef _STDDEF_H
#define _STDDEF_H

#ifdef __MAYN32__
typedef unsigned int  size_t;
typedef int           ptrdiff_t;
#else
typedef unsigned long size_t;
typedef long          ptrdiff_t;
#endif

typedef int wchar_t;

#ifndef NULL
#define NULL ((void *)0)
#endif

#define offsetof(type, member) ((size_t)&(((type *)0)->member))

#endif /* _STDDEF_H */
