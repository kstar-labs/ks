/* SPDX-License-Identifier: MIT */
/*
 * Process entry for the freestanding STB check. The kernel enters _start
 * with a 16-byte aligned rsp, whereas a C function expects the post-call
 * alignment (rsp % 16 == 8). Make one ordinary call into C instead of
 * letting the compiler treat _start as a called function.
 */
    .text
    .global _start
    .type _start, @function
_start:
    xor %rbp, %rbp
    and $-16, %rsp
    call stb_entry
    ud2
    .size _start, .-_start

    .section .note.GNU-stack,"",@progbits
