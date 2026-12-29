/*
 * stdarg.h — Variable arguments for word-addressable MAYN32/MAYN64
 */
#ifndef _STDARG_H
#define _STDARG_H

typedef char *va_list;

#define va_start(ap, last) ((ap) = (va_list)&(last) + sizeof(last))
#define va_arg(ap, type)   (*(type *)(((ap) += sizeof(type)) - sizeof(type)))
#define va_end(ap)         ((void)((ap) = (va_list)0))
#define va_copy(dest, src) ((void)((dest) = (src)))

#endif /* _STDARG_H */
