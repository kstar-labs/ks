/*
   SPDX-License-Identifier: MIT

   Minimal x86_64 host C type contract for the syscall-lab fake host.

   Real hosts (kt-demo etc.) provide their own type definitions. This header
   exists so the library can be compiled standalone under -nostdinc.
*/
#ifndef TYPES_H_
#define TYPES_H_

typedef unsigned char uint8_t;
typedef unsigned short uint16_t;
typedef unsigned int uint32_t;
typedef unsigned long long uint64_t;

typedef signed char int8_t;
typedef short int16_t;
typedef int int32_t;
typedef long long int64_t;

#if __STDC_VERSION__ < 202311L
typedef _Bool bool;
#define true  1
#define false 0
#endif

typedef unsigned long size_t;
typedef long ssize_t;
typedef unsigned long uintptr_t;
typedef long intptr_t;
typedef long ptrdiff_t;

typedef uint64_t vaddr_t;
typedef uint64_t paddr_t;

#define NULL ((void *)0)

#define INT8_MAX  (127)
#define INT8_MIN  (-128)
#define UINT8_MAX (255U)

#define INT16_MAX  (32767)
#define INT16_MIN  (-32768)
#define UINT16_MAX (65535U)

#define INT32_MAX  (2147483647L)
#define INT32_MIN  (-2147483648L)
#define UINT32_MAX (4294967295UL)

#define INT64_MAX  (9223372036854775807LL)
#define INT64_MIN  (-9223372036854775808LL)
#define UINT64_MAX (18446744073709551615ULL)

#define SIZE_MAX (18446744073709551615UL)

#define ARRAY_SIZE(arr) (sizeof(arr) / sizeof((arr)[0]))
#define offsetof(type, member) __builtin_offsetof(type, member)
#define container_of(ptr, type, member) \
    __extension__({ \
        const __typeof__(((type *)0)->member) *__mptr = (ptr); \
        (type *)((char *)__mptr - offsetof(type, member)); \
    })

#define MIN(a, b) \
    __extension__({ \
        __typeof__(a) _a = (a); \
        __typeof__(b) _b = (b); \
        _a < _b ? _a : _b; \
    })

#define MAX(a, b) \
    __extension__({ \
        __typeof__(a) _a = (a); \
        __typeof__(b) _b = (b); \
        _a > _b ? _a : _b; \
    })

#define CLAMP(x, lo, hi) MIN(MAX(x, lo), hi)
#define BIT(n)   (1UL << (n))
#define BIT64(n) (1ULL << (n))
#define ALIGN_UP(x, a)   (((x) + ((a) - 1)) & ~((a) - 1))
#define ALIGN_DOWN(x, a) ((x) & ~((a) - 1))
#define IS_ALIGNED(x, a) (((x) & ((a) - 1)) == 0)

#define PACKED       __attribute__((packed))
#define ALIGNED(n)   __attribute__((aligned(n)))
#define NORETURN     __attribute__((noreturn))
#define UNUSED       __attribute__((unused))
#define WEAK         __attribute__((weak))
#define ALIAS(alias) __attribute__((alias(#alias)))

#endif /* TYPES_H_ */
