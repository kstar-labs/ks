/* SPDX-License-Identifier: MIT */
/* Compile-only implementation probe for the AArch64 default prelude. */
#define KS_IMPLEMENTATION
#include "ks.h"

_Static_assert(NUM_REGS == 31, "AArch64 NUM_REGS");
_Static_assert(TRAP_FRAME_SIZE == 816, "AArch64 TRAP_FRAME_SIZE");
_Static_assert(sizeof(trap_frame_t) == TRAP_FRAME_SIZE,
               "AArch64 default trap frame size");
_Static_assert(__builtin_offsetof(trap_frame_t, r) == 0U, "AArch64 r offset");
_Static_assert(__builtin_offsetof(trap_frame_t, usp) == 248U,
               "AArch64 usp offset");
_Static_assert(__builtin_offsetof(trap_frame_t, elr) == 256U,
               "AArch64 elr offset");
_Static_assert(__builtin_offsetof(trap_frame_t, spsr) == 264U,
               "AArch64 spsr offset");
_Static_assert(__builtin_offsetof(trap_frame_t, q) == 288U,
               "AArch64 q offset");
_Static_assert(__builtin_offsetof(trap_frame_t, fpcr) == 800U,
               "AArch64 fpcr offset");
_Static_assert(__builtin_offsetof(trap_frame_t, fpsr) == 808U,
               "AArch64 fpsr offset");

int ks_stb_aarch64_impl_probe(void)
{
    trap_frame_t frame = { 0 };

    frame.r[8] = 139U; /* x8 = rt_sigreturn */
    if (ks_abi_nr(&frame) != 139U)
        return 1;
    ks_abi_set_ret(&frame, 7U);
    return (int)ks_abi_ret(&frame);
}
