/*
 * Default x86_64 portability shim for the syscall-lab STB header.
 *
 * The modular library expects the host to provide types.h, arch.h,
 * exception.h and an architecture trap frame. This prelude gives the
 * single-header release a self-contained x86_64 default.
 *
 * Advance use: define SYSCALL_LAB_HOST_SHIM before including syscall_lab.h
 * if the host already has its own types and trap_frame_t. In that mode the
 * host must provide uint8_t/uint16_t/uint32_t/uint64_t, the signed integer
 * types, size_t, uintptr_t, bool, NULL, UINT32_MAX, UINT64_MAX and
 * trap_frame_t before this header. Only x86_64 is supported by this
 * single-header release because the embedded syscall ABI is x86_64.
 */
#ifndef SYSCALL_LAB_HOST_SHIM

typedef __UINT8_TYPE__ uint8_t;
typedef __UINT16_TYPE__ uint16_t;
typedef __UINT32_TYPE__ uint32_t;
typedef __UINT64_TYPE__ uint64_t;

typedef __INT8_TYPE__ int8_t;
typedef __INT16_TYPE__ int16_t;
typedef __INT32_TYPE__ int32_t;
typedef __INT64_TYPE__ int64_t;

typedef __SIZE_TYPE__ size_t;
typedef __PTRDIFF_TYPE__ ptrdiff_t;
typedef __INTPTR_TYPE__ intptr_t;
typedef __UINTPTR_TYPE__ uintptr_t;
typedef long ssize_t;

#ifndef __cplusplus
typedef _Bool bool;
#define true 1
#define false 0
#endif

#ifndef NULL
#define NULL ((void *)0)
#endif

#ifndef INT8_MAX
#define INT8_MAX  127
#define INT8_MIN  (-128)
#endif
#ifndef UINT8_MAX
#define UINT8_MAX 255U
#endif
#ifndef INT16_MAX
#define INT16_MAX  32767
#define INT16_MIN  (-32768)
#endif
#ifndef UINT16_MAX
#define UINT16_MAX 65535U
#endif
#ifndef INT32_MAX
#define INT32_MAX  2147483647L
#define INT32_MIN  (-2147483648L)
#endif
#ifndef UINT32_MAX
#define UINT32_MAX 4294967295UL
#endif
#ifndef INT64_MAX
#define INT64_MAX  9223372036854775807LL
#define INT64_MIN  (-9223372036854775808LL)
#endif
#ifndef UINT64_MAX
#define UINT64_MAX 18446744073709551615ULL
#endif
#ifndef SIZE_MAX
#define SIZE_MAX ((size_t)-1)
#endif

#ifndef ARRAY_SIZE
#define ARRAY_SIZE(arr) (sizeof(arr) / sizeof((arr)[0]))
#endif
#ifndef offsetof
#define offsetof(type, member) __builtin_offsetof(type, member)
#endif
#ifndef container_of
#define container_of(ptr, type, member) \
    __extension__({ \
        const __typeof__(((type *)0)->member) *__mptr = (ptr); \
        (type *)((char *)__mptr - offsetof(type, member)); \
    })
#endif
#ifndef MIN
#define MIN(a, b) \
    __extension__({ \
        __typeof__(a) _a = (a); \
        __typeof__(b) _b = (b); \
        _a < _b ? _a : _b; \
    })
#endif
#ifndef MAX
#define MAX(a, b) \
    __extension__({ \
        __typeof__(a) _a = (a); \
        __typeof__(b) _b = (b); \
        _a > _b ? _a : _b; \
    })
#endif
#ifndef CLAMP
#define CLAMP(x, lo, hi) MIN(MAX(x, lo), hi)
#endif
#ifndef BIT
#define BIT(n)   (1UL << (n))
#endif
#ifndef BIT64
#define BIT64(n) (1ULL << (n))
#endif
#ifndef ALIGN_UP
#define ALIGN_UP(x, a)   (((x) + ((a) - 1)) & ~((a) - 1))
#endif
#ifndef ALIGN_DOWN
#define ALIGN_DOWN(x, a) ((x) & ~((a) - 1))
#endif
#ifndef IS_ALIGNED
#define IS_ALIGNED(x, a) (((x) & ((a) - 1)) == 0)
#endif
#ifndef PACKED
#define PACKED       __attribute__((packed))
#endif
#ifndef ALIGNED
#define ALIGNED(n)   __attribute__((aligned(n)))
#endif
#ifndef NORETURN
#define NORETURN     __attribute__((noreturn))
#endif
#ifndef UNUSED
#define UNUSED       __attribute__((unused))
#endif
#ifndef WEAK
#define WEAK         __attribute__((weak))
#endif
#ifndef ALIAS
#define ALIAS(alias) __attribute__((alias(#alias)))
#endif

#ifndef ARCH_X86_64
#if defined(__x86_64__)
#define ARCH_X86_64 1
#else
#error "syscall-lab STB single header currently supports x86_64 only"
#endif
#endif
#ifndef ARCH_AARCH64
#define ARCH_AARCH64 0
#endif
#ifndef ARCH_RISCV64
#define ARCH_RISCV64 0
#endif

#if !ARCH_X86_64 || ARCH_AARCH64 || ARCH_RISCV64
#error "syscall-lab STB single header currently supports x86_64 only"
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

#else /* SYSCALL_LAB_HOST_SHIM */

#if !defined(ARCH_X86_64)
#error "syscall-lab STB single header currently supports x86_64 only"
#endif
#ifndef ARCH_AARCH64
#define ARCH_AARCH64 0
#endif
#ifndef ARCH_RISCV64
#define ARCH_RISCV64 0
#endif
#if !ARCH_X86_64 || ARCH_AARCH64 || ARCH_RISCV64
#error "syscall-lab STB single header currently supports x86_64 only"
#endif

#endif /* SYSCALL_LAB_HOST_SHIM */

#ifndef SYSCALL_LAB_PROVIDE_STRING
#define SYSCALL_LAB_PROVIDE_STRING 0
#endif
