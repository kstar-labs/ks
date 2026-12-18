/* SPDX-License-Identifier: MIT */
#include "syscall_lab.h"

extern int stb_run_smoke(void);

static void stb_check_exit(int code)
{
    register long rax __asm__("rax") = 60;
    register long rdi __asm__("rdi") = code;

    __asm__ volatile("syscall"
                     :
                     : "r"(rax), "r"(rdi)
                     : "rcx", "r11", "memory");
    __builtin_unreachable();
}

void stb_entry(void)
{
    stb_check_exit(stb_run_smoke());
}
