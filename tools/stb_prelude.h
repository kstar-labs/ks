/*
 * Default x86_64 portability shim for the ks STB header.
 *
 * Base scalar types, limits and type helpers come from ktypes.h, which is a
 * compile-time dependency of ks. Linux signal/policy state types come from
 * kproc.h. This prelude still supplies x86_64
 * architecture selection and, unless KS_HOST_SHIM is defined, a default
 * trap_frame_t.
 *
 * Advanced use: define KS_HOST_SHIM before including ks.h if the host already
 * provides architecture selection and trap_frame_t. ktypes must still be
 * available on the include path. Only x86_64 is supported by this
 * single-header release because the embedded syscall ABI is x86_64.
 */
#include "ktypes.h"
#include "kproc.h"

#ifndef KS_HOST_SHIM

#ifndef ARCH_X86_64
#if defined(__x86_64__)
#define ARCH_X86_64 1
#else
#error "ks STB single header currently supports x86_64 only"
#endif
#endif
#ifndef ARCH_AARCH64
#define ARCH_AARCH64 0
#endif
#ifndef ARCH_RISCV64
#define ARCH_RISCV64 0
#endif

#if !ARCH_X86_64 || ARCH_AARCH64 || ARCH_RISCV64
#error "ks STB single header currently supports x86_64 only"
#endif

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

static inline bool arch_trap_frame_from_user(const void *frame_ptr)
{
    const trap_frame_t *frame = (const trap_frame_t *)frame_ptr;

    return (frame->cs & 3U) == 3U;
}

#else /* KS_HOST_SHIM */

#if !defined(ARCH_X86_64)
#error "ks STB single header currently supports x86_64 only"
#endif
#ifndef ARCH_AARCH64
#define ARCH_AARCH64 0
#endif
#ifndef ARCH_RISCV64
#define ARCH_RISCV64 0
#endif
#if !ARCH_X86_64 || ARCH_AARCH64 || ARCH_RISCV64
#error "ks STB single header currently supports x86_64 only"
#endif

#endif /* KS_HOST_SHIM */

#ifndef KS_PROVIDE_STRING
#define KS_PROVIDE_STRING 0
#endif
