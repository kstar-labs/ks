/*
   SPDX-License-Identifier: MIT

   ks compiler va_list compatibility header.

   The library is built with -nostdinc on embedded targets. GCC/Clang expose
   stdarg through these builtins, matching avatar-next's include/arg.h.
*/
#ifndef KS_ARG_H
#define KS_ARG_H

typedef __builtin_va_list ks_va_list;

#define ks_va_start(ap, last) __builtin_va_start(ap, last)
#define ks_va_arg(ap, type)   __builtin_va_arg(ap, type)
#define ks_va_end(ap)         __builtin_va_end(ap)
#define ks_va_copy(dst, src)  __builtin_va_copy(dst, src)

#endif /* KS_ARG_H */
