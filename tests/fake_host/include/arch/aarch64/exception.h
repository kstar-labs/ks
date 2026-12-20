/*
   SPDX-License-Identifier: MIT

   Minimal AArch64 trap frame for the fake host.

   Layout matches avatar-next include/arch/aarch64/exception.h: x0..x30,
   user sp, elr, spsr, tpidr_el0, padding, q0..q31, fpcr, fpsr.
*/
#ifndef AARCH64_EXCEPTION_H
#define AARCH64_EXCEPTION_H

#include "ktypes.h"

#define NUM_REGS 31

typedef struct {
    uint64_t r[NUM_REGS];
    uint64_t usp;
    uint64_t elr;
    uint64_t spsr;
    uint64_t tpidr_el0;
    uint64_t fp_pad;
    __uint128_t q[32];
    uint64_t fpcr;
    uint64_t fpsr;
} trap_frame_t;

static inline bool arch_trap_frame_from_user(const void *frame_ptr)
{
    const trap_frame_t *frame = (const trap_frame_t *)frame_ptr;
    return (frame->spsr & 0xfUL) == 0U;
}

#endif /* AARCH64_EXCEPTION_H */
