/*
   SPDX-License-Identifier: MIT

   syscall_lab_signal.h — Linux signal ABI constants shared by the host port
   and the native signal implementation.

   Host implementations of syscall_host_task_ops::send_signal and
   ::signal_state need the standard Linux signal numbers and SIG_DFL/SIG_IGN
   dispositions. Keeping them in a public header lets the STB single-header
   release expose the complete signal host contract without pulling in the
   native signal_struct implementation.
*/
#ifndef SYSCALL_LAB_SIGNAL_H
#define SYSCALL_LAB_SIGNAL_H

#define SYSCALL_LAB_NSIG 64U

#define SYSCALL_LAB_SIG_DFL 0ULL /* default action */
#define SYSCALL_LAB_SIG_IGN 1ULL /* ignore */

#define SYSCALL_LAB_SIGHUP     1
#define SYSCALL_LAB_SIGINT     2
#define SYSCALL_LAB_SIGQUIT    3
#define SYSCALL_LAB_SIGILL     4
#define SYSCALL_LAB_SIGTRAP    5
#define SYSCALL_LAB_SIGABRT    6
#define SYSCALL_LAB_SIGBUS     7
#define SYSCALL_LAB_SIGFPE     8
#define SYSCALL_LAB_SIGKILL    9
#define SYSCALL_LAB_SIGUSR1    10
#define SYSCALL_LAB_SIGSEGV    11
#define SYSCALL_LAB_SIGUSR2    12
#define SYSCALL_LAB_SIGPIPE    13
#define SYSCALL_LAB_SIGALRM    14
#define SYSCALL_LAB_SIGTERM    15
#define SYSCALL_LAB_SIGSTKFLT  16
#define SYSCALL_LAB_SIGCHLD    17
#define SYSCALL_LAB_SIGCONT    18
#define SYSCALL_LAB_SIGSTOP    19
#define SYSCALL_LAB_SIGTSTP    20
#define SYSCALL_LAB_SIGTTIN    21
#define SYSCALL_LAB_SIGTTOU    22
#define SYSCALL_LAB_SIGURG     23
#define SYSCALL_LAB_SIGXCPU    24
#define SYSCALL_LAB_SIGXFSZ    25
#define SYSCALL_LAB_SIGVTALRM  26
#define SYSCALL_LAB_SIGPROF    27
#define SYSCALL_LAB_SIGWINCH   28
#define SYSCALL_LAB_SIGIO      29
#define SYSCALL_LAB_SIGPWR     30
#define SYSCALL_LAB_SIGSYS     31

#endif /* SYSCALL_LAB_SIGNAL_H */
