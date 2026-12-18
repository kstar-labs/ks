/*
   SPDX-License-Identifier: MIT

   Host trap-frame contract used by the standalone syscall-lab build.

   The library only needs the architecture's trap_frame_t. Interrupt masking
   and full exception entry belong to the real host.
*/
#ifndef EXCEPTION_H
#define EXCEPTION_H

#include "types.h"
#include "arch.h"

#if ARCH_X86_64
#include "arch/x86_64/exception.h"
#else
#error "Fake host currently provides x86_64 trap frames only"
#endif

#endif /* EXCEPTION_H */
