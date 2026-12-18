/*
   SPDX-License-Identifier: MIT

   ks_signal.h — Linux signal ABI constants shared by the host port
   and the native signal implementation.

   Host implementations of ks_host_task_ops::send_signal and
   ::signal_state need the standard Linux signal numbers and SIG_DFL/SIG_IGN
   dispositions. Keeping them in a public header lets the STB single-header
   release expose the complete signal host contract without pulling in the
   native signal_struct implementation.
*/
#ifndef KS_SIGNAL_H
#define KS_SIGNAL_H

#define KS_NSIG 64U

#define KS_SIG_DFL 0ULL /* default action */
#define KS_SIG_IGN 1ULL /* ignore */

#define KS_SIGHUP     1
#define KS_SIGINT     2
#define KS_SIGQUIT    3
#define KS_SIGILL     4
#define KS_SIGTRAP    5
#define KS_SIGABRT    6
#define KS_SIGBUS     7
#define KS_SIGFPE     8
#define KS_SIGKILL    9
#define KS_SIGUSR1    10
#define KS_SIGSEGV    11
#define KS_SIGUSR2    12
#define KS_SIGPIPE    13
#define KS_SIGALRM    14
#define KS_SIGTERM    15
#define KS_SIGSTKFLT  16
#define KS_SIGCHLD    17
#define KS_SIGCONT    18
#define KS_SIGSTOP    19
#define KS_SIGTSTP    20
#define KS_SIGTTIN    21
#define KS_SIGTTOU    22
#define KS_SIGURG     23
#define KS_SIGXCPU    24
#define KS_SIGXFSZ    25
#define KS_SIGVTALRM  26
#define KS_SIGPROF    27
#define KS_SIGWINCH   28
#define KS_SIGIO      29
#define KS_SIGPWR     30
#define KS_SIGSYS     31

#endif /* KS_SIGNAL_H */
