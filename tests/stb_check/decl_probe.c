/* SPDX-License-Identifier: MIT */
#include "syscall_lab.h"
#include "syscall_lab.h"

_Static_assert(SYSCALL_LAB_NSIG == 64U, "public NSIG");
_Static_assert(SYSCALL_LAB_SIGCHLD == 17, "public SIGCHLD");
_Static_assert(SYSCALL_LAB_SIG_IGN == 1ULL, "public SIG_IGN");

int stb_decl_probe(void)
{
    void (*handler)(trap_frame_t *) = syscall_handler;
    return (handler != NULL) + (int)SYSCALL_LAB_VERSION_MAJOR +
           (int)sizeof(trap_frame_t) / 1024;
}
