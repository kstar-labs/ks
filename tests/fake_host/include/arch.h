/*
   SPDX-License-Identifier: MIT

   Fake host architecture selection.

   The standalone smoke test targets x86_64. Real hosts select their own
   architecture flags on the compiler command line.
*/
#ifndef ARCH_H
#define ARCH_H

#if !defined(ARCH_X86_64) && !defined(ARCH_AARCH64) && !defined(ARCH_RISCV64)
#define ARCH_X86_64 1
#endif

#ifndef ARCH_X86_64
#define ARCH_X86_64 0
#endif
#ifndef ARCH_AARCH64
#define ARCH_AARCH64 0
#endif
#ifndef ARCH_RISCV64
#define ARCH_RISCV64 0
#endif

#if ARCH_X86_64
#define ARCH_NAME "x86_64"
#elif ARCH_AARCH64
#define ARCH_NAME "aarch64"
#elif ARCH_RISCV64
#define ARCH_NAME "riscv64"
#else
#error "Unsupported architecture"
#endif

#define ARCH_INCLUDE_PATH(arch, file) "arch/" #arch "/" #file

#endif /* ARCH_H */
