/*
   SPDX-License-Identifier: MIT

   syscall-lab host C-runtime memory/string contract.

   These functions are part of the host runtime (for kt-demo they already live in
   host/lib/string.c). The syscall library declares exactly the subset it uses
   instead of depending on a host include directory layout.
*/
#ifndef SYSCALL_LAB_STRING_H
#define SYSCALL_LAB_STRING_H

#include "types.h"

void *memcpy(void *dst, const void *src, size_t count);
void *memset(void *dst, int value, size_t count);
size_t strlen(const char *s);

#endif /* SYSCALL_LAB_STRING_H */
