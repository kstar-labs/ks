/* SPDX-License-Identifier: MIT */
/*
 * Compile-only probe for KS_HOST_SHIM on AArch64. The host supplies its own
 * trap_frame_t and NUM_REGS; ks must not define either one.
 */
#define KS_HOST_SHIM
#define ARCH_X86_64 0
#define ARCH_AARCH64 1
#define ARCH_RISCV64 0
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

#define KS_IMPLEMENTATION
#include "ks.h"

_Static_assert(NUM_REGS == 31, "host-provided NUM_REGS");
_Static_assert(sizeof(trap_frame_t) == 816U, "host-provided AArch64 frame");

int ks_stb_aarch64_host_shim_probe(void)
{
    trap_frame_t frame = { 0 };

    frame.r[8] = 39U;
    frame.r[0] = 3U;
    if (ks_abi_nr(&frame) != 39U)
        return 1;
    if (ks_abi_ret(&frame) != 3U)
        return 2;
    ks_abi_set_ret(&frame, 9U);
    return (int)ks_abi_ret(&frame);
}
