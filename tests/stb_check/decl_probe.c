/* SPDX-License-Identifier: MIT */
#include "ks.h"
#include "ks.h"

_Static_assert(KS_NSIG == 64U, "public NSIG");
_Static_assert(KS_SIGCHLD == 17, "public SIGCHLD");
_Static_assert(KS_SIG_IGN == 1ULL, "public SIG_IGN");

int stb_decl_probe(void)
{
    void (*handler)(trap_frame_t *) = ks_handler;
    return (handler != NULL) + (int)KS_VERSION_MAJOR +
           (int)sizeof(trap_frame_t) / 1024;
}
