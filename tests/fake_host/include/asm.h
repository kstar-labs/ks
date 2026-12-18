/*
   SPDX-License-Identifier: MIT

   Assembly function-symbol macros for the fake host. The standalone C build
   does not assemble the host entry stub, but keeping this header resolver
   complete makes the arch contract explicit.
*/
#ifndef ASM_H
#define ASM_H

#include "arch.h"

#if ARCH_AARCH64
#define ASM_TYPE_CHAR %
#else
#define ASM_TYPE_CHAR @
#endif

#define FUNCS(name) \
    .globl name; \
    .type name, ASM_TYPE_CHAR function; \
    name:

#define FUNCE(name) .size name, .- name

#define LFUNCS(name) \
    .type name, ASM_TYPE_CHAR function; \
    name:

#define LFUNCE(name) .size name, .- name

#endif /* ASM_H */
