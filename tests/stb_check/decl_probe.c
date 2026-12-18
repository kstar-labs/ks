/* SPDX-License-Identifier: MIT */
#include "syscall_lab.h"
#include "syscall_lab.h"

int stb_decl_probe(void)
{
    void (*handler)(trap_frame_t *) = syscall_handler;
    return (handler != NULL) + (int)SYSCALL_LAB_VERSION_MAJOR +
           (int)sizeof(trap_frame_t) / 1024;
}
