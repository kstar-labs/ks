/*
   SPDX-License-Identifier: MIT

   Host-backed network syscall handlers used when NET=1 and native net is off.
*/
#ifndef KERNEL_SYSCALL_HOST_NET_H
#define KERNEL_SYSCALL_HOST_NET_H

#include "types.h"

void hostnet_socket_handler(uint64_t regs[6]);
void hostnet_socketpair_handler(uint64_t regs[6]);
void hostnet_bind_handler(uint64_t regs[6]);
void hostnet_listen_handler(uint64_t regs[6]);
void hostnet_accept_handler(uint64_t regs[6], bool accept4);
void hostnet_connect_handler(uint64_t regs[6]);
void hostnet_getsockname_handler(uint64_t regs[6]);
void hostnet_getpeername_handler(uint64_t regs[6]);
void hostnet_sendto_handler(uint64_t regs[6]);
void hostnet_recvfrom_handler(uint64_t regs[6]);
void hostnet_setsockopt_handler(uint64_t regs[6]);
void hostnet_getsockopt_handler(uint64_t regs[6]);
void hostnet_shutdown_handler(uint64_t regs[6]);
void hostnet_sendmsg_handler(uint64_t regs[6]);
void hostnet_recvmsg_handler(uint64_t regs[6]);

#endif /* KERNEL_SYSCALL_HOST_NET_H */
