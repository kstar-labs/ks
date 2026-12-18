/*
   SPDX-License-Identifier: MIT

   Standard-C bridge for the fake host smoke test.

   This file is compiled with the system C headers. fake_host.c is compiled
   freestanding with the library's host type contract, so libc access and the
   setjmp/longjmp exit simulator are kept on this side of the boundary.
*/
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

int fake_host_smoke(void);

static jmp_buf g_exit_jmp;
static int g_exit_jmp_active;
static int g_exit_status;

void fake_platform_vprintf(const char *fmt, va_list ap)
{
    vprintf(fmt, ap);
}

int fake_platform_vformat(char *buf, int size, const char *fmt, va_list ap)
{
    return vsnprintf(buf, (size_t)size, fmt, ap);
}

void fake_platform_printf(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
}

void fake_platform_do_exit(int status)
{
    if (!g_exit_jmp_active)
        exit(status);

    g_exit_status = status;
    longjmp(g_exit_jmp, 1);
}

int fake_platform_capture_exit(void (*fn)(void), int *status)
{
    g_exit_status = -1;
    g_exit_jmp_active = 1;

    if (setjmp(g_exit_jmp) == 0) {
        fn();
        g_exit_jmp_active = 0;
        return 0;
    }

    g_exit_jmp_active = 0;
    if (status != NULL)
        *status = g_exit_status;
    return 1;
}

int main(void)
{
    return fake_host_smoke();
}
