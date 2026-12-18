/*
   SPDX-License-Identifier: MIT

   syscall-lab compiler va_list compatibility header.

   The library is built with -nostdinc on embedded targets. GCC/Clang expose
   stdarg through these builtins, matching avatar-next's include/arg.h.
*/
#ifndef SYSCALL_LAB_ARG_H
#define SYSCALL_LAB_ARG_H

typedef __builtin_va_list syscall_lab_va_list;

#define syscall_lab_va_start(ap, last) __builtin_va_start(ap, last)
#define syscall_lab_va_arg(ap, type)   __builtin_va_arg(ap, type)
#define syscall_lab_va_end(ap)         __builtin_va_end(ap)
#define syscall_lab_va_copy(dst, src)  __builtin_va_copy(dst, src)

#endif /* SYSCALL_LAB_ARG_H */
