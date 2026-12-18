/* SPDX-License-Identifier: MIT */
/* Compile-only probe for the advanced SYSCALL_LAB_HOST_SHIM mode. */
#define SYSCALL_LAB_HOST_SHIM
#include "types.h"
#include "arch.h"
#include "exception.h"
#define SYSCALL_LAB_IMPLEMENTATION
#include "syscall_lab.h"
