/*
   SPDX-License-Identifier: MIT

   Host-backed FS helper entry points used by syscall.c when the file syscall
   frontend is enabled but the original avatar-next fs/io implementation is not.
*/
#ifndef KERNEL_SYSCALL_HOST_FS_H
#define KERNEL_SYSCALL_HOST_FS_H

#include "types.h"
#include "linux/syscall_internal.h"

void hostfs_mkdirat_handler(uint64_t regs[6], task_t *current);
void hostfs_ftruncate_handler(uint64_t regs[6], task_t *current);
void hostfs_fsync_handler(uint64_t regs[6], uint64_t syscall_num);
void hostfs_statfs_handler(uint64_t regs[6], uint64_t syscall_num);

#endif /* KERNEL_SYSCALL_HOST_FS_H */
