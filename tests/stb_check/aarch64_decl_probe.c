/* SPDX-License-Identifier: MIT */
/* Compile-only declaration probe for the AArch64 default prelude. */
#include "ks.h"
#include "ks.h"

_Static_assert(KS_NSIG == 64U, "public NSIG");
_Static_assert(NUM_REGS == 31, "AArch64 NUM_REGS");
_Static_assert(sizeof(trap_frame_t) == 816U, "AArch64 trap frame size");

int ks_stb_aarch64_decl_probe(void)
{
    void (*handler)(trap_frame_t *) = ks_handler;
    return (handler != NULL) + (int)KS_VERSION_MAJOR +
           (int)sizeof(trap_frame_t) / 1024;
}
