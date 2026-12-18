/*
   SPDX-License-Identifier: MIT

   Copyright (c) 2026 Avatar OS project
*/

#ifndef KS_ABI_H
#define KS_ABI_H

/*
   include/ks_abi.h — 系统调用寄存器访问公共接口

   将 trap_frame 的架构差异封装在各架构子目录,
   让 kernel/linux 代码只依赖统一 ABI 访问函数。
*/

#include "arch.h"
#include "exception.h"

#if ARCH_AARCH64
#include "arch/aarch64/ks_abi.h"
#elif ARCH_RISCV64
#include "arch/riscv64/ks_abi.h"
#elif ARCH_X86_64
#include "arch/x86_64/ks_abi.h"
#else
#error "Unsupported architecture for syscall ABI"
#endif

#endif /* KS_ABI_H */
