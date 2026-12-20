/*
 * Default portability shim for the ks STB header.
 *
 * Base scalar types, limits and type helpers come from ktypes.h, which is a
 * compile-time dependency of ks. Linux signal/policy state types come from
 * kproc.h. This prelude selects x86_64 or AArch64 from the compiler target
 * (or from a host-provided ARCH_* value) and, unless KS_HOST_SHIM is defined,
 * supplies the default NUM_REGS and trap_frame_t for the selected
 * architecture.
 *
 * Advanced use: define KS_HOST_SHIM before including ks.h if the host already
 * provides architecture selection, NUM_REGS and trap_frame_t. ktypes.h and
 * kproc.h must still be available on the include path.
 */
#include "ktypes.h"
#include "kproc.h"

/* Host definitions win; otherwise infer the architecture from the compiler. */
#ifndef ARCH_X86_64
#if defined(__x86_64__)
#define ARCH_X86_64 1
#else
#define ARCH_X86_64 0
#endif
#endif
#ifndef ARCH_AARCH64
#if defined(__aarch64__)
#define ARCH_AARCH64 1
#else
#define ARCH_AARCH64 0
#endif
#endif
#ifndef ARCH_RISCV64
#define ARCH_RISCV64 0
#endif

#if (ARCH_X86_64 + ARCH_AARCH64 + ARCH_RISCV64) != 1
#error "ks STB single header requires exactly one of ARCH_X86_64 or ARCH_AARCH64"
#endif
#if ARCH_RISCV64
#error "ks STB single header supports x86_64 and AArch64 only"
#endif

#ifndef KS_HOST_SHIM

#if ARCH_AARCH64

#define NUM_REGS 31

/*
   Layout matches avatar-next include/arch/aarch64/exception.h
   (TRAP_FRAME_SIZE = 816); the comment above each field records its offset
   as used by the AArch64 exception entry/restore assembly.
*/
typedef struct {
    uint64_t r[NUM_REGS]; /* x0..x30, offset 0 */
    uint64_t usp;         /* offset 248 */
    uint64_t elr;         /* offset 256 */
    uint64_t spsr;        /* offset 264 */
    uint64_t tpidr_el0;   /* offset 272 */
    uint64_t fp_pad;      /* offset 280, aligns q[] to 16 bytes */
    __uint128_t q[32];    /* q0..q31, offset 288 */
    uint64_t fpcr;        /* offset 800 */
    uint64_t fpsr;        /* offset 808 */
} trap_frame_t;

#define TRAP_FRAME_SIZE 816

_Static_assert(sizeof(trap_frame_t) == TRAP_FRAME_SIZE,
               "AArch64 trap_frame_t must match TRAP_FRAME_SIZE");
_Static_assert(sizeof(trap_frame_t) % 16U == 0U,
               "AArch64 trap_frame_t must be 16-byte aligned in size");
_Static_assert(__builtin_offsetof(trap_frame_t, usp) == 248U,
               "AArch64 trap_frame_t usp offset");
_Static_assert(__builtin_offsetof(trap_frame_t, elr) == 256U,
               "AArch64 trap_frame_t elr offset");
_Static_assert(__builtin_offsetof(trap_frame_t, spsr) == 264U,
               "AArch64 trap_frame_t spsr offset");
_Static_assert(__builtin_offsetof(trap_frame_t, tpidr_el0) == 272U,
               "AArch64 trap_frame_t tpidr_el0 offset");
_Static_assert(__builtin_offsetof(trap_frame_t, q) == 288U,
               "AArch64 trap_frame_t q offset");
_Static_assert(__builtin_offsetof(trap_frame_t, fpcr) == 800U,
               "AArch64 trap_frame_t fpcr offset");
_Static_assert(__builtin_offsetof(trap_frame_t, fpsr) == 808U,
               "AArch64 trap_frame_t fpsr offset");

#else /* ARCH_X86_64 */

struct trap_frame {
    uint64_t r15;
    uint64_t r14;
    uint64_t r13;
    uint64_t r12;
    uint64_t r11;
    uint64_t r10;
    uint64_t r9;
    uint64_t r8;
    uint64_t rbp;
    uint64_t rdi;
    uint64_t rsi;
    uint64_t rdx;
    uint64_t rcx;
    uint64_t rbx;
    uint64_t rax;
    uint64_t vector;
    uint64_t error_code;
    uint64_t rip;
    uint64_t cs;
    uint64_t rflags;
    uint64_t rsp;
    uint64_t ss;
};

typedef struct trap_frame trap_frame_t;

#endif /* ARCH_AARCH64 */

static inline bool arch_trap_frame_from_user(const void *frame_ptr)
{
    const trap_frame_t *frame = (const trap_frame_t *)frame_ptr;

#if ARCH_AARCH64
    return (frame->spsr & 0xfUL) == 0U; /* EL0t */
#else
    return (frame->cs & 3U) == 3U;
#endif
}

#else /* KS_HOST_SHIM */

/*
   The host provides trap_frame_t, NUM_REGS and architecture headers before
   including ks.h. ks only keeps the selected ARCH_* macro consistent.
*/

#endif /* KS_HOST_SHIM */

#ifndef KS_PROVIDE_STRING
#define KS_PROVIDE_STRING 0
#endif
