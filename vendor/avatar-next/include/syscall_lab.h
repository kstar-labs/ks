/*
   SPDX-License-Identifier: MIT

   syscall-lab public convenience header.

   A host includes this after providing the architecture headers (types.h,
   arch.h, exception.h, arch/<arch>/exception.h) and registers its
   syscall_host_* ops. The entry point is syscall_handler(trap_frame_t *).

   Stage 5 still exposes the current libsyscall ABI-number/errno header
   (linux/syscall_internal.h) here; splitting out a minimal public numbers
   header is follow-up cleanup that does not change the syscall surface.
*/
#ifndef SYSCALL_LAB_H
#define SYSCALL_LAB_H

#include "types.h"
#include "arch.h"
#include "exception.h"
#include "syscall_abi.h"
#include "syscall_host.h"
#include "linux/syscall_lab_config.h"
#include "linux/syscall_internal.h"
#include "linux/syscall.h"

#endif /* SYSCALL_LAB_H */
