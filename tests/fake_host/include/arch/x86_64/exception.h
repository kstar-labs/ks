/*
   SPDX-License-Identifier: MIT

   x86_64 trap frame layout used by lib/syscall ABI accessors.

   The layout matches the order produced by the SYSCALL/ISR entry stubs:
   r15..r8, rbp..rax, vector, error code, then the hardware frame.
*/
#ifndef X86_64_EXCEPTION_H
#define X86_64_EXCEPTION_H

#include "ktypes.h"

typedef struct {
    uint64_t r15, r14, r13, r12;
    uint64_t r11, r10, r9, r8;
    uint64_t rbp, rdi, rsi, rdx;
    uint64_t rcx, rbx, rax;

    uint64_t vector;
    uint64_t error_code;

    uint64_t rip;
    uint64_t cs;
    uint64_t rflags;
    uint64_t rsp;
    uint64_t ss;
} trap_frame_t;

static inline bool arch_trap_frame_from_user(const void *frame_ptr)
{
    const trap_frame_t *frame = (const trap_frame_t *)frame_ptr;
    return (frame->cs & 3U) == 3U;
}

#endif /* X86_64_EXCEPTION_H */
