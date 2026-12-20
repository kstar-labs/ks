/*
   SPDX-License-Identifier: MIT

   Copyright (c) 2026 Avatar OS project
*/

#ifndef KS_ABI_H
#define KS_ABI_H

/*
   include/ks_abi.h — 系统调用寄存器访问公共接口

   将 trap_frame 的架构差异封装在各架构子目录,
   让 ks 代码只依赖统一 ABI 访问函数。
*/

#include "arch.h"

/*
   Each architecture shim is self-guarded by its ARCH_* macro, so the
   amalgamated single header can carry every implementation at once and the
   compiler selects the active one.
*/
#include "arch/aarch64/ks_abi.h"
#include "arch/riscv64/ks_abi.h"
#include "arch/x86_64/ks_abi.h"

#endif /* KS_ABI_H */
