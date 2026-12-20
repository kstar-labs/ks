/*
   SPDX-License-Identifier: MIT

   Host trap-frame contract used by the standalone ks build.

   The library only needs the architecture's trap_frame_t. Interrupt masking
   and full exception entry belong to the real host.
*/
#ifndef EXCEPTION_H
#define EXCEPTION_H

#include "ktypes.h"
#include "arch.h"

#if ARCH_X86_64
#include "arch/x86_64/exception.h"
#elif ARCH_AARCH64
#include "arch/aarch64/exception.h"
#else
#error "Fake host currently provides x86_64 and AArch64 trap frames only"
#endif

#endif /* EXCEPTION_H */
