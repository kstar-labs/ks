/*
   SPDX-License-Identifier: MIT

   ks public convenience header.

   Base types come from ktypes.h, which is a compile-time dependency of this
   header. A host includes this after providing the architecture headers
   (arch.h, exception.h, arch/<arch>/exception.h) and registers its
   ks_host_* ops. The entry point is ks_handler(trap_frame_t *).

   Stage 5 still exposes the current ks ABI-number/errno header
   (linux/syscall_internal.h) here; splitting out a minimal public numbers
   header is follow-up cleanup that does not change the syscall surface.
*/
#ifndef KS_H
#define KS_H

#include "ktypes.h"
#include "arch.h"
#include "exception.h"
#include "ks_abi.h"
#include "ks_host.h"
#include "linux/ks_config.h"
#include "linux/syscall_internal.h"
#include "linux/syscall.h"

#endif /* KS_H */
