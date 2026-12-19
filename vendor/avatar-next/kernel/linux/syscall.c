/*
   SPDX-License-Identifier: MIT

   Copyright (c) 2026 Avatar OS project
*/

#include "linux/ks_config.h"
#include "ks_host.h"

/*
 * KS_ENABLE_FS selects the host-backed file syscall frontend. File/fd/poll/
 * epoll ABI calls go through the file/fd host port in ks_host.h.
 */
#if KS_ENABLE_FS
#include "fs/kernel_stat.h"
#include "linux/ks_host_fs.h"
#endif

#if KS_ENABLE_NET
#include "linux/ks_host_net.h"
#endif

#include "linux/syscall.h"
#include "linux/syscall_internal.h"

/* ext4 镜像 write_time 作为墙上时钟基准，见 sys_gettimeofday()。 */
static uint64_t g_wall_time_base_s;
#include "linux/syscall_trace.h"
#include "ks_log.h"
#include "ks_string.h"
#include "arch.h"
#include "exception.h"
#include "ks_abi.h"
#if ARCH_RISCV64
#include "arch/riscv64/satp_utils.h"
#endif



/* ─────────────────────────────────────────────────────────────────
   Unblock parent waiting for a specific child (or any child)
   ─────────────────────────────────────────────────────────────────
*/

/* syscall entry counter(brk.c 等的调试日志会引用) */
volatile uint32_t g_syscall_entry_count = 0;

/*
   流式追踪(直接打 UART)现在只由 syscall 模块位控制：
       make ... LOG=debug LOG_MODULES=syscall

   原来这里还有两道门 —— 一道是写死的堆阈值(heap_end >= 0x3000000, 新程序
   根本够不到), 一道是 syscall 号白名单。两道都删了：要筛什么用 LOG_MODULES,
   而不是在代码里猜。

   注意流式追踪只在 DEBUG 级, 且模块位放行时才输出；崩溃后回看请用环形缓冲
   (kernel/linux/syscall_trace.c), 它常开, 不受等级影响。
*/
/* syscall 号 → 名字在 kernel/linux/syscall_trace.c, 环形缓冲和流式追踪共用一份,
   免得两边各维护一个迟早对不上的表。
*/

#if ARCH_X86_64
/* ─────────────────────────────────────────────────────────────────
   Linux x86_64 → 内部统一系统调用号翻译

   busybox-x86_64 使用 Linux x86_64 syscall 号, 而下面的 switch 分支
   使用 AArch64/RISC-V 的通用 Linux syscall 号(两者已在 AARCH64/RISC-V
   上共享)。这个翻译层把 x86_64 号映射到对应分支, 同时对参数布局不同
   的 syscall(open/stat/access/readlink 等)原地调整 regs[]。
   ─────────────────────────────────────────────────────────────────
*/
static void x86_translate_syscall(uint64_t *nr, uint64_t regs[9])
{
    switch (*nr) {
    /* ── 基础 I/O ── */
    case 0:
        *nr = LINUX_SYS_READ;
        break; /* read */
    case 1:
        *nr = LINUX_SYS_WRITE;
        break; /* write */
    case 2:    /* open(path,flags,mode) → openat(AT_FDCWD,path,flags,mode) */
        regs[3] = regs[2];
        regs[2] = regs[1];
        regs[1] = regs[0];
        regs[0] = (uint64_t)(int64_t)AT_FDCWD;
        *nr = LINUX_SYS_OPENAT;
        break;
    case 3:
        *nr = LINUX_SYS_CLOSE;
        break; /* close */
    case 4:    /* stat(path,buf) → newfstatat(AT_FDCWD,path,buf,0) */
        regs[3] = 0;
        regs[2] = regs[1];
        regs[1] = regs[0];
        regs[0] = (uint64_t)(int64_t)AT_FDCWD;
        *nr = LINUX_SYS_NEWFSTATAT;
        break;
    case 5:
        *nr = LINUX_SYS_FSTAT;
        break; /* fstat */
    case 6:    /* lstat(path,buf) → newfstatat(AT_FDCWD,path,buf,0) */
        regs[3] = 0;
        regs[2] = regs[1];
        regs[1] = regs[0];
        regs[0] = (uint64_t)(int64_t)AT_FDCWD;
        *nr = LINUX_SYS_NEWFSTATAT;
        break;
    case 7:
        *nr = X86_SYS_POLL;
        break; /* poll */
    case 8:
        *nr = LINUX_SYS_LSEEK;
        break; /* lseek */
    case 9:
        *nr = LINUX_SYS_MMAP;
        break; /* mmap */
    case 10:
        *nr = LINUX_SYS_MPROTECT;
        break; /* mprotect */
    case 11:
        *nr = LINUX_SYS_MUNMAP;
        break; /* munmap */
    case 25:
        *nr = LINUX_SYS_MREMAP;
        break; /* mremap */
    case 28:   /* madvise(addr,len,advice) -> 内部 233（目前是静默成功桩） */
        *nr = LINUX_SYS_MADVISE;
        break; /* madvise */
    case 12:
        *nr = LINUX_SYS_BRK;
        break; /* brk */
    case 13:
        *nr = LINUX_SYS_RT_SIGACTION;
        break; /* rt_sigaction */
    case 14:
        *nr = LINUX_SYS_RT_SIGPROCMASK;
        break; /* rt_sigprocmask */
    case 15:
        *nr = LINUX_SYS_RT_SIGRETURN;
        break; /* rt_sigreturn */
    case 16:
        *nr = LINUX_SYS_IOCTL;
        break; /* ioctl */
    case 17:
        *nr = LINUX_SYS_PREAD64;
        break; /* pread64 */
    case 18:
        *nr = LINUX_SYS_PWRITE64;
        break; /* pwrite64 */
    case 19:
        *nr = LINUX_SYS_READV;
        break; /* readv */
    case 20:
        *nr = LINUX_SYS_WRITEV;
        break; /* writev */
    case 21:   /* access(path,mode) → faccessat(AT_FDCWD,path,mode,0) */
        regs[3] = 0;
        regs[2] = regs[1];
        regs[1] = regs[0];
        regs[0] = (uint64_t)(int64_t)AT_FDCWD;
        *nr = LINUX_SYS_FACCESSAT;
        break;
    case 22:
        /* pipe(fds) → pipe2(fds, 0)。第二个寄存器是用户残留值，必须显式清零：
           pipe2 现在会校验 flags，不清零会被当成非法 flags 返回 EINVAL。 */
        regs[1] = 0;
        *nr = LINUX_SYS_PIPE2;
        break;
    case 23:
        *nr = X86_SYS_SELECT;
        break; /* select(nfds,r,w,e,timeval*) */
    case 24:
        *nr = LINUX_SYS_SCHED_YIELD;
        break; /* sched_yield */
    case 26:
#if KS_ENABLE_FS
        *nr = SYSCALL_STUB_OK;
#else
        *nr = SYSCALL_STUB_ENOSYS;
#endif
        break; /* msync → stub 0 (or ENOSYS while FS is disabled) */
    case 32:   /* dup(oldfd): x86_64 → 内部 dup 实现（与 aarch64/riscv 的 23 同） */
        *nr = LINUX_SYS_DUP;
        break;
    case 33: /* dup2(oldfd,newfd) → dup3(oldfd,newfd,0) */
        regs[2] = 0;
        *nr = LINUX_SYS_DUP3;
        break;
    case 35:
        *nr = LINUX_SYS_NANOSLEEP;
        break; /* nanosleep */
    case 230:
        *nr = LINUX_SYS_CLOCK_NANOSLEEP;
        break; /* clock_nanosleep（x86_64） */
    /*
       getitimer(36) / setitimer(38)：x86_64 原来没有这两条翻译, 于是落到
       default: 返回 ENOSYS —— 主 switch 里那个 case 103 桩对 x86_64 根本
       不可达。转到内部编号(= aarch64/riscv64 的号)去交给同一份实现。
       alarm(37) 不映射：musl 的 alarm() 本身就是走 setitimer 实现的。
    */
    case 36:
        *nr = 102;
        break; /* getitimer → 内部 __NR_getitimer */
    case 38:
        *nr = 103;
        break; /* setitimer → 内部 __NR_setitimer */
    case 39:
        *nr = LINUX_SYS_GETPID;
        break; /* getpid */
    case 40:
        *nr = LINUX_SYS_SENDFILE;
        break; /* sendfile / sendfile64 (x86_64) */
    case 187:
        *nr = LINUX_SYS_SENDFILE;
        break; /* sendfile64 (x86_64 compat) */
    case 41:
        *nr = LINUX_SYS_SOCKET;
        break; /* socket */
    case 42:
        *nr = LINUX_SYS_CONNECT;
        break; /* connect */
    case 43:
        *nr = LINUX_SYS_ACCEPT;
        break; /* accept */
    case 44:
        *nr = LINUX_SYS_SENDTO;
        break; /* sendto */
    case 45:
        *nr = LINUX_SYS_RECVFROM;
        break; /* recvfrom */
    case 46:
        *nr = LINUX_SYS_SENDMSG;
        break; /* sendmsg */
    case 47:
        *nr = LINUX_SYS_RECVMSG;
        break; /* recvmsg */
    case 48:
        *nr = LINUX_SYS_SHUTDOWN;
        break; /* shutdown */
    case 49:
        *nr = LINUX_SYS_BIND;
        break; /* bind */
    case 50:
        *nr = LINUX_SYS_LISTEN;
        break; /* listen */
    case 51:
        *nr = LINUX_SYS_GETSOCKNAME;
        break; /* getsockname */
    case 52:
        *nr = LINUX_SYS_GETPEERNAME;
        break; /* getpeername */
    case 53:
        *nr = LINUX_SYS_SOCKETPAIR;
        break; /* socketpair */
    case 54:
        *nr = LINUX_SYS_SETSOCKOPT;
        break; /* setsockopt */
    case 55:
        *nr = LINUX_SYS_GETSOCKOPT;
        break; /* getsockopt */
    case 56:   /* clone: x86_64 ABI 顺序 flags,stack,ptid,ctid,tls
                        内部 ABI 顺序 flags,stack,ptid,tls,ctid
                        需要交换 arg3↔arg4
               */
    {
        uint64_t tmp = regs[3];
        regs[3] = regs[4];
        regs[4] = tmp;
    }
        *nr = LINUX_SYS_CLONE;
        break;
    case 57:          /* fork(): musl 直接 syscall, 不传参数 → rdi/rsi/... 是垃圾。
                        必须显式构造 flags=SIGCHLD (17), 其余清零。
                      */
        regs[0] = 17; /* SIGCHLD */
        regs[1] = 0;
        regs[2] = 0;
        regs[3] = 0;
        regs[4] = 0;
        regs[5] = 0;
        *nr = LINUX_SYS_CLONE;
        break;
    case 58:          /* vfork(): 同理, 构造 CLONE_VM|CLONE_VFORK|SIGCHLD。
                        但当前内核把 CLONE_VM 当线程走, 会出错。
                        为兼容 busybox sh 的 fork+exec, 这里退化为普通 fork。
                      */
        regs[0] = 17; /* SIGCHLD: 走 fork 路径(拷贝地址空间) */
        regs[1] = 0;
        regs[2] = 0;
        regs[3] = 0;
        regs[4] = 0;
        regs[5] = 0;
        *nr = LINUX_SYS_CLONE;
        break;
    case 59:
        *nr = LINUX_SYS_EXECVE;
        break; /* execve */
    case 60:
        *nr = LINUX_SYS_EXIT;
        break; /* exit */
    case 61:
        *nr = LINUX_SYS_WAIT4;
        break; /* wait4 */
    case 62:
        *nr = LINUX_SYS_KILL;
        break; /* kill */
    case 63:
        *nr = LINUX_SYS_UNAME;
        break; /* uname */
    case 72:
        *nr = LINUX_SYS_FCNTL;
        break; /* fcntl */
    case 74:
        *nr = LINUX_SYS_FSYNC;
        break; /* fsync */
    case 75:
        *nr = LINUX_SYS_FDATASYNC;
        break; /* fdatasync */
    case 77:
        *nr = LINUX_SYS_FTRUNCATE;
        break; /* ftruncate */
    case 79:
        *nr = LINUX_SYS_GETCWD;
        break; /* getcwd */
    case 80:
        *nr = LINUX_SYS_CHDIR;
        break; /* chdir */
    case 316:  /* x86_64 renameat2 → 归一化 AArch64/RISC-V 号 */
        *nr = LINUX_SYS_RENAMEAT2;
        break;

    /* x86_64 xattr（188..199）→ 内部唯一号，主 switch 返回 ENOTSUP。
       内核没有 xattr 存储；ENOTSUP 让 shutil.copystat 忽略，ENOSYS 会让
       copytree 直接失败（setuptools 的 *.egg-info.__bkp__）。 */
    case 188:
    case 189:
    case 190:
    case 191:
    case 192:
    case 193:
    case 194:
    case 195:
    case 196:
    case 197:
    case 198:
    case 199:
        *nr = 0x7FFFFF00ULL;
        break;

    case 82: /* rename(old,new) → renameat(AT_FDCWD,old,AT_FDCWD,new) */
        regs[3] = regs[1];
        regs[2] = (uint64_t)(int64_t)AT_FDCWD;
        regs[1] = regs[0];
        regs[0] = (uint64_t)(int64_t)AT_FDCWD;
        *nr = LINUX_SYS_RENAMEAT;
        break;
    case 83: /* mkdir(path,mode) → mkdirat(AT_FDCWD,path,mode) */
        regs[2] = regs[1];
        regs[1] = regs[0];
        regs[0] = (uint64_t)(int64_t)AT_FDCWD;
        *nr = LINUX_SYS_MKDIRAT;
        break;
    case 84: /* rmdir(path) → unlinkat(AT_FDCWD,path,AT_REMOVEDIR) */
        regs[2] = 0x200;
        regs[1] = regs[0];
        regs[0] = (uint64_t)(int64_t)AT_FDCWD;
        *nr = LINUX_SYS_UNLINKAT;
        break;
    case 85: /* creat(path,mode) → openat(AT_FDCWD,path,O_CREAT|O_WRONLY|O_TRUNC,mode) */
        regs[3] = regs[1];
        regs[2] = 0x241;
        regs[1] = regs[0];
        regs[0] = (uint64_t)(int64_t)AT_FDCWD;
        *nr = LINUX_SYS_OPENAT;
        break;
    case 86: /* link(old,new) → linkat(AT_FDCWD,old,AT_FDCWD,new,0)。
                宿主未实现 linkat 时 handler 仍返回 EPERM，保留 dropbear
                生成 host key 时的回退行为。 */
        regs[4] = 0;
        regs[3] = regs[1];
        regs[2] = (uint64_t)(int64_t)AT_FDCWD;
        regs[1] = regs[0];
        regs[0] = (uint64_t)(int64_t)AT_FDCWD;
        *nr = LINUX_SYS_LINKAT;
        break;
    case 87: /* unlink(path) → unlinkat(AT_FDCWD,path,0) */
        regs[2] = 0;
        regs[1] = regs[0];
        regs[0] = (uint64_t)(int64_t)AT_FDCWD;
        *nr = LINUX_SYS_UNLINKAT;
        break;
    case 88: /* symlink(target,linkpath) → symlinkat(target,AT_FDCWD,linkpath) */
        regs[2] = regs[1];
        regs[1] = (uint64_t)(int64_t)AT_FDCWD;
        *nr = LINUX_SYS_SYMLINKAT;
        break;
    case 90:
        *nr = LINUX_SYS_CHMOD;
        break; /* chmod：交给 chmod_handler（普通文件 ENOSYS；pty 返回 0） */
    case 91:
        *nr = LINUX_SYS_FCHMOD;
        break; /* fchmod：同上 */
    case 92:
        *nr = LINUX_SYS_CHOWN;
        break; /* chown：交给 chown_handler（普通文件 ENOSYS；pty 返回 0） */
    case 93:
        *nr = LINUX_SYS_FCHOWN;
        break; /* fchown：同上 */
    case 89:   /* readlink(path,buf,bufsiz) → readlinkat(AT_FDCWD,path,buf,bufsiz) */
        regs[3] = regs[2];
        regs[2] = regs[1];
        regs[1] = regs[0];
        regs[0] = (uint64_t)(int64_t)AT_FDCWD;
        *nr = LINUX_SYS_READLINKAT;
        break;
    case 95:
        *nr = LINUX_SYS_UMASK;
        break; /* umask */
    case 97:
        *nr = LINUX_SYS_GETRLIMIT;
        break; /* getrlimit */
    case 98:
        *nr = LINUX_SYS_GETRUSAGE;
        break; /* getrusage */
    case 99:
        *nr = LINUX_SYS_SYSINFO;
        break; /* sysinfo */
    case 100:
        *nr = LINUX_SYS_TIMES;
        break; /* times */
    case 102:
        *nr = LINUX_SYS_GETUID;
        break; /* getuid */
    case 104:
        *nr = LINUX_SYS_GETGID;
        break; /* getgid */
    case 105:
        *nr = LINUX_SYS_SETUID;
        break; /* setuid */
    case 106:
        *nr = LINUX_SYS_SETGID;
        break; /* setgid */
    case 107:
        *nr = LINUX_SYS_GETEUID;
        break; /* geteuid */
    case 108:
        *nr = LINUX_SYS_GETEGID;
        break; /* getegid */
    case 109:
        *nr = LINUX_SYS_SETPGID;
        break; /* setpgid */
    case 110:
        *nr = LINUX_SYS_GETPPID;
        break; /* getppid */
    case 111:  /* getpgrp() → getpgid(0) */
        regs[0] = 0;
        *nr = LINUX_SYS_GETPGID;
        break;
    case 112:
        *nr = LINUX_SYS_SETSID;
        break; /* setsid */
    case 115:
        *nr = LINUX_SYS_GETGROUPS;
        break; /* getgroups */
    case 116:
        *nr = LINUX_SYS_SETGROUPS;
        break; /* setgroups */
    /*
       x86_64 的 setresuid/getresuid/setresgid/getresgid = 117..120，
       内部用 aarch64/riscv64 的 147..150。之前没映射 →
       musl 的 seteuid()/seteuid() 全落 ENOSYS（LTP setgroups03 在这里
       TBROK）。
    */
    case 117:
        *nr = LINUX_SYS_SETRESUID;
        break; /* setresuid */
    case 118:
        *nr = LINUX_SYS_GETRESUID;
        break; /* getresuid */
    case 119:
        *nr = LINUX_SYS_SETRESGID;
        break; /* setresgid */
    case 120:
        *nr = LINUX_SYS_GETRESGID;
        break; /* getresgid */
    case 121:
        *nr = LINUX_SYS_GETPGID;
        break; /* getpgid */
    case 124:
        *nr = LINUX_SYS_GETSID;
        break; /* getsid */
    case 135:
        *nr = LINUX_SYS_PERSONALITY;
        break; /* personality */
    case 127:
        *nr = LINUX_SYS_RT_SIGPENDING;
        break; /* rt_sigpending */
    case 131:
        *nr = LINUX_SYS_SIGALTSTACK;
        break; /* sigaltstack */
    case 157:
        *nr = LINUX_SYS_PRCTL;
        break; /* prctl */
    case 158:
        *nr = X86_SYS_ARCH_PRCTL;
        break; /* arch_prctl */
    case 160:
        *nr = LINUX_SYS_SETRLIMIT;
        break; /* setrlimit */
    case 165:
        /* x86_64 __NR_mount；之前误映射成 GETRUSAGE，mount 根本到不了 */
        *nr = 40; /* aarch64/riscv __NR_mount */
        break;
    case 166:
        *nr = 39; /* aarch64/riscv __NR_umount2 */
        break;
    case 186:
        *nr = LINUX_SYS_GETTID;
        break; /* gettid */
    case 200:  /* x86_64 __NR_tkill；内部号 130（200 本身是 BIND，不能直落） */
        *nr = LINUX_SYS_TKILL;
        break;
    case 202:
        *nr = LINUX_SYS_FUTEX;
        break; /* futex */
    case 213:  /* epoll_create(size) → epoll_create1(0) */
        regs[0] = 0;
        *nr = LINUX_SYS_EPOLL_CREATE1;
        break;
    case 217:
        *nr = LINUX_SYS_GETDENTS64;
        break; /* getdents64 */
    case 218:
        *nr = LINUX_SYS_SET_TID_ADDR;
        break; /* set_tid_address */
    case 228:
        *nr = LINUX_SYS_CLOCK_GETTIME;
        break; /* clock_gettime */
    /*
       eventfd(2)：x86_64 是 284（只有 count，没有 flags），
       eventfd2 是 290（count, flags）。内部统一用 asm-generic 的 19。
       284 必须显式把 flags 清零，否则 rsi 里的用户残留值会被
       eventfd2_handler 当成非法 flag 返回 EINVAL。
    */
    case 284:
        regs[1] = 0;
        *nr = LINUX_SYS_EVENTFD2;
        break; /* eventfd */
    case 290:
        *nr = LINUX_SYS_EVENTFD2;
        break; /* eventfd2 */
    case 231:
        *nr = LINUX_SYS_EXIT_GROUP;
        break; /* exit_group */
    case 309:  /* x86_64 __NR_getcpu → 通用号 168 */
        *nr = LINUX_SYS_GETCPU;
        break;
    case 232: /* epoll_wait(epfd,events,max,timeout) → epoll_pwait(sigmask=NULL) */
        regs[4] = 0;
        regs[5] = 0;
        *nr = LINUX_SYS_EPOLL_PWAIT;
        break;
    case 233:
        *nr = LINUX_SYS_EPOLL_CTL;
        break; /* epoll_ctl */
    case 234:
        *nr = LINUX_SYS_TGKILL;
        break; /* tgkill */
    case 247:
        *nr = LINUX_SYS_WAITID;
        break; /* waitid */
    case 257:
        *nr = LINUX_SYS_OPENAT;
        break; /* openat */
    case 258:
        *nr = LINUX_SYS_MKDIRAT;
        break; /* mkdirat */
    case 133:
        *nr = LINUX_SYS_MKNOD;
        break; /* mknod */
    case 259:
        *nr = LINUX_SYS_MKNODAT;
        break; /* mknodat */
    case 262:
        *nr = LINUX_SYS_NEWFSTATAT;
        break; /* newfstatat */
    case 260:
        *nr = 54; /* riscv64/aarch64 __NR_fchownat，交给 chown_handler */
        break;
    case 263:
        *nr = LINUX_SYS_UNLINKAT;
        break; /* unlinkat */
    case 264:
        *nr = LINUX_SYS_RENAMEAT;
        break; /* renameat */
    case 266:
        *nr = LINUX_SYS_SYMLINKAT;
        break; /* symlinkat */
    case 267:
        *nr = LINUX_SYS_READLINKAT;
        break; /* readlinkat */
    case 268:
        *nr = 53; /* riscv64/aarch64 __NR_fchmodat，交给 chmod_handler */
        break;
    case 269:
        *nr = LINUX_SYS_FACCESSAT;
        break; /* faccessat */
    case 270:
        *nr = LINUX_SYS_PSELECT6;
        break; /* pselect6 */
    case 271:
        *nr = LINUX_SYS_PPOLL;
        break; /* ppoll */
    case 273:
        *nr = LINUX_SYS_SET_ROBUST_LIST;
        break; /* set_robust_list */
    case 274:
        *nr = LINUX_SYS_GET_ROBUST_LIST;
        break; /* get_robust_list */
    case 292:
        *nr = LINUX_SYS_DUP3;
        break; /* dup3 */
    case 293:
        *nr = LINUX_SYS_PIPE2;
        break; /* pipe2 */
    case 288:
        *nr = LINUX_SYS_ACCEPT4;
        break; /* accept4 */
    case 291:
        *nr = LINUX_SYS_EPOLL_CREATE1;
        break; /* epoll_create1 */
    case 280:
        /* utimensat(dirfd,path,times,flags)：参数布局和 asm-generic 的
           88 完全一致，直接交给内部 88。 */
        *nr = 88;
        break;
    case 281:
        *nr = LINUX_SYS_EPOLL_PWAIT;
        break; /* epoll_pwait */
    case 322:
        /* x86_64 的 execveat（aarch64/riscv64 上是 281）。
           musl 的 fexecve() 走这里；dropbear 用它 re-exec 子进程。 */
        *nr = LINUX_SYS_EXECVEAT;
        break;
    case 302:
        *nr = LINUX_SYS_PRLIMIT64;
        break; /* prlimit64 */
    case 318:
        *nr = LINUX_SYS_GETRANDOM;
        break; /* getrandom */
    case 334:
        *nr = X86_SYS_RSEQ;
        break; /* rseq */
    case 169:
        *nr = LINUX_SYS_REBOOT;
        break; /* reboot */
    /*
       下面几条是主 switch 里**按 x86_64 原始号**实现的（见 case 137/138/162/
       265/324）。以前它们靠 default 的"保持原号"落进去；现在 default 改成
       UNKNOWN 了，必须在这里显式放行，否则 statfs/sync/linkat/membarrier
       全部变成 ENOSYS —— LTP 的 tst_fs_type 就是被这个打挂的。
    */
    case 137: /* statfs */
        *nr = 137;
        break;
    case 138: /* fstatfs */
        *nr = 138;
        break;
    case 162: /* sync */
        *nr = 162;
        break;
    case 265: /* linkat */
        *nr = 265;
        break;
    case 324: /* membarrier */
        *nr = 324;
        break;

    /*
       没翻译过的 x86 号**不能**原样落进主 switch：主 switch 的 case 用的是
       AArch64/RISC-V 号，两个号段大量重叠，落进去就是"执行了另一个系统调用"。
       实测两个例子：
         x86 261 = futimesat，内部 261 = prlimit64 → musl 的 utimensat 回退
                 拿到的 errno 是 ESRCH(3) 而不是 ENOSYS；
         x86 204 = sched_getaffinity，内部 204 = getsockname → busybox nproc
                 报 "can't get pid 0's affinity: Bad file descriptor"。
       统一打上 UNKNOWN 标记，由 ks_handler 记一条 Unknown + 返回 ENOSYS。

       例外：Avatar 私有 syscall 号段（apps 直接 syscall 的 SYS_*）必须原样
       放行 —— 0x4000 是文件操作、0x5000 是进程/内存/时间。它们远大于
       Linux x86_64 的号段（<=460），不会和真 syscall 撞车。
    */
    default:
        if (*nr >= 0x4000U && *nr < 0x6000U)
            break; /* 私有 ABI：保持原号 */
        *nr = SYSCALL_STUB_UNKNOWN;
        break;
    }
}
#endif

/* ─────────────────────────────────────────────────────────────────
   reboot(2)
   ─────────────────────────────────────────────────────────────────
   参数和 Linux 一致：(magic1, magic2, cmd, arg)。
   busybox 的 reboot/poweroff 就是这条；CMD_RESTART 走固件复位，
   CMD_POWER_OFF 走已有的 platform_shutdown()。
*/
#define LINUX_REBOOT_MAGIC1        0xfee1deadU
#define LINUX_REBOOT_MAGIC2        672274793U /* 0x28121969 */
#define LINUX_REBOOT_MAGIC2A       85072278U  /* 0x05121996 */
#define LINUX_REBOOT_MAGIC2B       369367448U /* 0x16041998 */
#define LINUX_REBOOT_CMD_RESTART   0x01234567U
#define LINUX_REBOOT_CMD_POWER_OFF 0x4321fedcU

static void reboot_handler(uint64_t regs[9])
{
    uint32_t magic1 = (uint32_t)regs[0];
    uint32_t magic2 = (uint32_t)regs[1];
    uint32_t cmd = (uint32_t)regs[2];

    if (magic1 != LINUX_REBOOT_MAGIC1 ||
        (magic2 != LINUX_REBOOT_MAGIC2 && magic2 != LINUX_REBOOT_MAGIC2A && magic2 != LINUX_REBOOT_MAGIC2B)) {
        regs[0] = (uint64_t)(int64_t)-EINVAL;
        return;
    }

    /*
     * Stage 4A: platform reboot/shutdown is a host system op. The original
     * platform calls are now implemented by the host behind this port.
     */
    if (cmd == LINUX_REBOOT_CMD_RESTART) {
        KLOG_INFO("[reboot] restart requested\n");
        int rc = ks_reboot();
        regs[0] = (uint64_t)(int64_t)(rc < 0 ? rc : 0);
        return;
    }

    if (cmd == LINUX_REBOOT_CMD_POWER_OFF) {
        KLOG_INFO("[reboot] poweroff requested\n");
        int rc = ks_shutdown();
        regs[0] = (uint64_t)(int64_t)(rc < 0 ? rc : 0);
        return;
    }

    regs[0] = (uint64_t)(int64_t)-EINVAL;
}

#if !KS_ENABLE_FS
/*
   Basic Linux write console host path. With FS off there is no fd/VFS layer;
   fd 1/2 still need to work for early userspace and the Stage 5 smoke test.
   Other fds are left for the later host fd/VFS port.
*/
static void host_console_write_handler(uint64_t regs[6])
{
    int fd = (int)(int32_t)regs[0];
    const char *ubuf = (const char *)regs[1];
    uint64_t len = regs[2];

    if (fd != 1 && fd != 2) {
        regs[0] = (uint64_t)(int64_t)-EBADF;
        return;
    }
    if (len == 0) {
        regs[0] = 0;
        return;
    }
    if (ubuf == NULL) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }

    char kbuf[256];
    uint64_t done = 0;
    while (done < len) {
        uint64_t n = len - done;
        if (n > sizeof(kbuf))
            n = sizeof(kbuf);
        if (copy_from_user_bytes(ubuf + done, kbuf, n) < 0) {
            regs[0] = (done > 0) ? done : (uint64_t)(int64_t)-EFAULT;
            return;
        }
        if (ks_log_write(kbuf, n) < 0) {
            regs[0] = (done > 0) ? done : (uint64_t)(int64_t)-ENOSYS;
            return;
        }
        done += n;
    }
    regs[0] = done;
}
#endif

/* ─────────────────────────────────────────────────────────────────
   Main syscall dispatcher
   ─────────────────────────────────────────────────────────────────
*/
void ks_handler(trap_frame_t *frame)
{
    g_syscall_entry_count++;
    uint64_t syscall_num = ks_abi_nr(frame);
#if ARCH_X86_64
    {
        struct ks_host_signal_state *sigstate = ks_signal_state();

        if (sigstate != NULL) {
            sigstate->restart_syscall_nr = syscall_num;
            sigstate->restart_rip =
                frame->rip >= 2U ? frame->rip - 2U : 0U;
        }
    }
#endif
    uint64_t regs[9] = { 0 };
    for (int i = 0; i < 6; i++) {
        regs[i] = ks_abi_arg(frame, i);
    }

#if ARCH_X86_64
    /* 翻译前的原始号, 只有下面那条 stub 日志要看 —— 所以声明也留在这个
       块里。放外面的话, 其它架构上它就是一条 -Wunused-variable。
    */
    uint64_t raw_syscall_num = syscall_num;
    /* 将 Linux x86_64 syscall 号翻译为下方 switch 使用的内部编号 */
    x86_translate_syscall(&syscall_num, regs);
    /* 翻译表打的两个伪编号：由这里直接返回 */
    if (syscall_num == SYSCALL_STUB_OK) {
        if (g_syscall_entry_count <= 16) {
            KLOG_SYSCALL("[syscall:x86] raw=%llu -> stub0 args=[0x%llx,0x%llx,0x%llx,0x%llx,0x%llx,0x%llx]\n",
                         raw_syscall_num, regs[0], regs[1], regs[2], regs[3], regs[4], regs[5]);
        }
        ks_abi_set_ret(frame, 0);
        return;
    }
    if (syscall_num == SYSCALL_STUB_ENOSYS) {
        KLOG_SYSCALL("[syscall:x86] raw=%llu -> stub ENOSYS\n", raw_syscall_num);
        ks_abi_set_ret(frame, (uint64_t)(int64_t)-ENOSYS);
        return;
    }
    if (syscall_num == SYSCALL_STUB_UNKNOWN) {
        KLOG_WARN_ONCE("[syscall] Unknown syscall: %llu\n", raw_syscall_num);
        ks_abi_set_ret(frame, (uint64_t)(int64_t)-ENOSYS);
        return;
    }
#endif

    /*
       Host-backed mode: kernel/linux/core is not compiled. The switch keeps
       handler signatures with task_t for source compatibility, but the minimal
       host core ignores the pointer and uses ks_host_task_ops instead.
    */
    task_t *current = NULL;
    bool trace_sc = ks_current_is_user_process();
    uint32_t trace_tid = ks_current_tid();
    uint64_t syscall_start_ns = kernel_get_ns();

    /*
       常开记录：每条 syscall 往本 CPU 的环形缓冲写一条(入口填参数, 出口回填
       返回值)。不碰 UART, 不加锁 —— 崩溃是事后才知道的, "补录"不成立,
       所以这里不能做成开关。回看用 syscall_trace_dump() / /proc/syscalls。
    */
    syscall_trace_enter((uint16_t)trace_tid, (uint32_t)syscall_num, regs[0], regs[1], regs[2]);

    if (trace_sc) {
        /* Stage 3: host memory mode has no in-library mm heap fields. */
        KLOG_SYSCALL(
            "[strace] pid=%u %s(%llu) a0=0x%llx a1=0x%llx a2=0x%llx a3=0x%llx a4=0x%llx a5=0x%llx\n",
            trace_tid, syscall_trace_name(syscall_num), syscall_num, regs[0], regs[1], regs[2], regs[3], regs[4],
            regs[5]);
    }

    /*
     * 每次 syscall 入口 poll UART：弥补关中断期间 timer 无法触发的窗口。
     * 这是原生 tty 的职责；host-backed FS 不编译 tty。
     */


    /* Dropbear 调试：pid>=7 所有 syscall 都打 */
    /* if (current && current->id >= 7) */

    switch (syscall_num) {
#if KS_ENABLE_AVATAR_ABI
    /* ── 自定义系统调用(向后兼容)────────────────────────── */
    case SYS_EXIT:
        sys_exit((int)regs[0]);
        break;
    case SYS_YIELD:
        regs[0] = sys_yield();
        break;
    case SYS_GETPID:
        regs[0] = sys_getpid();
        break;
    case SYS_SLEEP:
        regs[0] = sys_sleep(regs[0]);
        break;
#if KS_ENABLE_EXEC
    case SYS_EXECVE: {
        const char *pathname = (const char *)regs[0];
        char **argv = (char **)regs[1];
        char **envp = (char **)regs[2];
        regs[0] = sys_execve(pathname, argv, envp, frame);
        break;
    }
#endif
    case SYS_BRK: {
        void *addr = (void *)regs[0];
        regs[0] = (uint64_t)sys_brk(addr);
        break;
    }
    case SYS_SBRK: {
        int64_t inc = (int64_t)regs[0];
        regs[0] = (uint64_t)sys_sbrk(inc);
        break;
    }
    case SYS_WRITE: {
        regs[0] = sys_write((const char *)regs[0], regs[1]);
        break;
    }
    case SYS_READ: {
        regs[0] = sys_read((char *)regs[0], regs[1]);
        break;
    }
    case SYS_OPEN: {
        regs[0] = sys_open((const char *)regs[0], (int)regs[1], (int)regs[2]);
        break;
    }
    case SYS_CLOSE: {
        regs[0] = sys_close((int)regs[0]);
        break;
    }
    case SYS_GETTIMEOFDAY: {
        regs[0] = sys_gettimeofday((struct timeval *)regs[0], (void *)regs[1]);
        break;
    }
#endif

    /* ── Linux AArch64 标准系统调用 ─────────────────────────────── */

    /* --- 进程管理 --- */
    case LINUX_SYS_EXIT:
        exit_handler(regs);
        break;

    case LINUX_SYS_EXIT_GROUP:
        exit_group_handler(regs);
        break;

    case LINUX_SYS_REBOOT:
        reboot_handler(regs);
        break;

#if KS_ENABLE_PROC_CREATE
    case LINUX_SYS_CLONE:
        host_clone_handler(regs, frame);
        break;
#endif

#if KS_ENABLE_EXEC
    case LINUX_SYS_EXECVE:
        host_execve_handler(regs, frame);
        break;

    case LINUX_SYS_EXECVEAT:
        host_execveat_handler(regs, frame);
        break;
#endif

    case LINUX_SYS_WAIT4:
        wait_handler(regs, current);
        break;

    case LINUX_SYS_WAITID:
        /*
           waitid 与 wait4 的参数布局不同：
             wait4 (pid,  status,  options, rusage)
             waitid(idtype, id,    infop,   options, rusage)
           以前两者共用 wait_handler, 于是 wait_handler 把 waitid 的
           regs[1](id, 一个小整数)当成 int *wstatus 去写 —— 写地址 0x4
           → #PF → 异常处理死循环 → 整机挂死。

           按 waitid 语义要填 siginfo_t, 本内核未实现, 这里明确返回
           ENOSYS。宁可"未实现", 也不要崩。
        */
        regs[0] = (uint64_t)(int64_t)-ENOSYS;
        break;

    case LINUX_SYS_SET_TID_ADDR:
    case LINUX_SYS_GETTID:
    case LINUX_SYS_GETPID:
    case LINUX_SYS_GETPPID:
    case LINUX_SYS_GETUID:
    case LINUX_SYS_GETEUID:
    case LINUX_SYS_GETGID:
    case LINUX_SYS_GETEGID:
    case LINUX_SYS_SETUID:
    case LINUX_SYS_SETGID:
    case LINUX_SYS_SETRESUID:
    case LINUX_SYS_GETRESUID:
    case LINUX_SYS_SETRESGID:
    case LINUX_SYS_GETRESGID:
    case LINUX_SYS_SETPGID:
    case LINUX_SYS_GETPGID:
    case LINUX_SYS_GETSID:
    case LINUX_SYS_SETSID:
        proc_ids_handler(syscall_num, regs, current);
        break;

    case LINUX_SYS_GETGROUPS:
    case LINUX_SYS_SETGROUPS:
        syscall_groups_handler(syscall_num, regs, current);
        break;

    case LINUX_SYS_FUTEX:
        futex_handler(regs);
        break;

    case X86_SYS_ARCH_PRCTL: {
#if ARCH_X86_64
        arch_prctl_handler(regs, current);
#else
        regs[0] = (uint64_t)(int64_t)-ENOSYS;
#endif
        break;
    }

    case X86_SYS_RSEQ:
        regs[0] = (uint64_t)(int64_t)-ENOSYS;
        break;

    case LINUX_SYS_KILL:
        kill_handler(regs, current);
        break;

    case LINUX_SYS_TKILL:
        tkill_handler(regs);
        break;

    case LINUX_SYS_TGKILL:
        tgkill_handler(regs);
        break;

    case LINUX_SYS_SCHED_YIELD:
        sched_yield_handler(regs);
        break;

    /*
     * ks stage 1: filesystem/fd/io disabled.
     * Original cases are kept below; enable KS_ENABLE_FS to restore.
     * While disabled, write(1/2) uses the host console path; the remaining
     * fd/VFS syscall numbers fall through to the default ENOSYS handler.
     */
#if !KS_ENABLE_FS
    case LINUX_SYS_WRITE:
        host_console_write_handler(regs);
        break;
#endif
#if KS_ENABLE_FS
    /* --- 文件描述符 --- */
    case LINUX_SYS_READ:
        read_handler(regs, current);
        break;

    case LINUX_SYS_READV:
        readv_handler(regs, current);
        break;

    case LINUX_SYS_PREAD64:
        pread64_handler(regs, current);
        break;

    case LINUX_SYS_WRITE:
        write_handler(regs, current);
        break;

    case LINUX_SYS_WRITEV:
        writev_handler(regs, current);
        break;

    case LINUX_SYS_PWRITE64:
        pwrite64_handler(regs, current);
        break;

    case LINUX_SYS_LSEEK:
        lseek_handler(regs, current);
        break;

    case LINUX_SYS_FACCESSAT:
    case LINUX_SYS_FACCESSAT2:
        faccessat_handler(regs, current);
        break;

    case LINUX_SYS_RENAMEAT:
        renameat_handler(regs, current);
        break;

    case LINUX_SYS_RENAMEAT2:
        renameat2_handler(regs, current);
        break;

    case LINUX_SYS_UNLINKAT:
        unlinkat_handler(regs, current);
        break;

    case LINUX_SYS_MKNODAT:
        mknod_handler(regs, current, true);
        break;

    case LINUX_SYS_MKNOD:
        mknod_handler(regs, current, false);
        break;

    case LINUX_SYS_MKDIRAT: {
        hostfs_mkdirat_handler(regs, current);
        break;
    }

    case LINUX_SYS_OPENAT:
        openat_handler(regs, current);
        break;

    case LINUX_SYS_CLOSE:
        close_handler(regs, current);
        break;

    case LINUX_SYS_DUP:
        dup_handler(regs, current);
        break;

    case LINUX_SYS_DUP3:
        dup3_handler(regs, current);
        break;

    case LINUX_SYS_FCNTL:
        fcntl_handler(regs, current);
        break;

    case LINUX_SYS_PIPE2:
        pipe2_handler(regs, current);
        break;

    case LINUX_SYS_GETDENTS64:
        getdents64_handler(regs, current);
        break;

    case LINUX_SYS_FSTAT:
        fstat_handler(regs, current);
        break;

    case LINUX_SYS_NEWFSTATAT:
        newfstatat_handler(regs, current);
        break;

    case LINUX_SYS_READLINKAT:
        readlinkat_handler(regs, current);
        break;

    case LINUX_SYS_FSYNC:
    case LINUX_SYS_FDATASYNC: {
        hostfs_fsync_handler(regs, syscall_num);
        break;
    }

    case LINUX_SYS_FTRUNCATE: {
        hostfs_ftruncate_handler(regs, current);
        break;
    }

    case LINUX_SYS_SENDFILE:
        sendfile_handler(regs, current);
        break;

    /* --- 目录操作 --- */
    case LINUX_SYS_GETCWD:
        getcwd_handler(regs, current);
        break;

    case LINUX_SYS_CHDIR:
        chdir_handler(regs, current);
        break;

    /* --- ioctl --- */
    case LINUX_SYS_IOCTL:
        ioctl_handler(regs, current);
        break;

    case X86_SYS_POLL:
    case LINUX_SYS_PPOLL:
        poll_handler(regs, syscall_num, current);
        break;

    case X86_SYS_SELECT:
    case LINUX_SYS_PSELECT6:
        select_handler(regs, syscall_num, current);
        break;

    /* --- epoll --- */
    case LINUX_SYS_EPOLL_CREATE1:
        epoll_create1_handler(regs, current);
        break;

    case LINUX_SYS_EPOLL_CTL:
        epoll_ctl_handler(regs, current);
        break;

    case LINUX_SYS_EPOLL_PWAIT:
        epoll_pwait_handler(regs, current);
        break;

    case LINUX_SYS_EVENTFD2:
        eventfd2_handler(regs, current);
        break;
#endif

    /* --- 信号系统(实现位于 kernel/linux/signal.c)--- */
    case LINUX_SYS_RT_SIGACTION:
        sigaction_handler(regs, current);
        break;

    case LINUX_SYS_RT_SIGPROCMASK:
        sigprocmask_handler(regs, current);
        break;

    case LINUX_SYS_SIGALTSTACK:
        sigaltstack_handler(regs, current);
        break;

    case LINUX_SYS_RT_SIGPENDING:
        sigpending_handler(regs, current);
        break;

    case LINUX_SYS_RT_SIGRETURN:
        sigreturn_handler(regs, current, frame);
        break;

    /* --- 系统信息 --- */
    case LINUX_SYS_UNAME: {
        /*
           先在内核里构造完整结构再一次性 copy_to_user：
             - 坏指针返回 EFAULT（以前逐个 copy_string_to_user 并忽略返回值，
               uname((void*)-1) 会"成功"）
             - 整个结构 memset 过，字段 NUL 之后的填充字节不会被泄漏
               （LTP uname04 专门查这个）
        */
        struct kernel_utsname u;
        memset(&u, 0, sizeof(u));
        /*
           注意：这里是**内核**结构体，不能再用 copy_string_to_user
           （它把目标当用户指针做 user_range_ok 校验，内核栈地址会被
           拒绝，字段保持全 0 —— uname01 于是报 sysname 不是 Linux）。
        */
#define UTS_SET(field, s) \
    do { \
        size_t _n = strlen(s); \
        if (_n >= sizeof(u.field)) \
            _n = sizeof(u.field) - 1; \
        memcpy(u.field, (s), _n); \
    } while (0)
        UTS_SET(sysname, "Linux");
        UTS_SET(nodename, "avatar");
        UTS_SET(release, "5.15.0");
        UTS_SET(version, "#1 SMP");
#if ARCH_RISCV64
        UTS_SET(machine, "riscv64");
#elif ARCH_AARCH64
        UTS_SET(machine, "aarch64");
#else
        UTS_SET(machine, "x86_64");
#endif
        UTS_SET(domainname, "");
#undef UTS_SET

        if (copy_to_user_bytes(&u, (void *)regs[0], sizeof(u)) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            break;
        }
        regs[0] = 0;
        break;
    }

    case LINUX_SYS_SYSINFO: {
        struct kernel_sysinfo si;
        uint16_t procs = 0;

        if (!regs[0]) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            break;
        }

        memset(&si, 0, sizeof(si));
        si.uptime = (int64_t)(ks_uptime_ms() / 1000ULL);
        /* Stage 3: memory information is a host memory port. */
        si.totalram = ks_total_pages();
        si.freeram = ks_free_pages();
        si.mem_unit = ks_page_size();

        procs = (uint16_t)ks_process_count();
        si.procs = procs;

        regs[0] = (copy_to_user_bytes(&si, (void *)regs[0], sizeof(si)) >= 0) ? 0 : (uint64_t)(int64_t)-EFAULT;
        break;
    }

    /*
       getcpu(cpu*, node*, tcache) —— 用户态观测当前任务落在哪颗逻辑 CPU。

       musl 的 sched_getcpu() 就是这条；也是 task 基础设施回归(多核分发,
       跨核唤醒)唯一不依赖内核日志的判据。node 恒 0(本内核无 NUMA)。
    */
    case LINUX_SYS_GETCPU: {
        uint64_t ucpu = regs[0];
        uint64_t unode = regs[1];
        uint32_t cpu = ks_current_cpu();
        uint32_t node = 0;

        if (ucpu && copy_to_user_bytes(&cpu, (void *)ucpu, sizeof(cpu)) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            break;
        }
        if (unode && copy_to_user_bytes(&node, (void *)unode, sizeof(node)) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            break;
        }
        regs[0] = 0;
        break;
    }

    case LINUX_SYS_CLOCK_GETTIME: {
        if (regs[1]) {
            struct kernel_timespec ts;
            uint64_t ns = kernel_get_ns();
            if ((int)regs[0] == 0 /* CLOCK_REALTIME */)
                ns += g_wall_time_base_s * 1000000000ULL;
            ts.tv_sec = (int64_t)(ns / 1000000000ULL);
            ts.tv_nsec = (int64_t)(ns % 1000000000ULL);
            /* 用户指针必须校验后再写；x86 上未映射的 raw syscall 号可能
               误落到这里（例如 setreuid=113），直接 ts->tv_sec 会写坏地址。 */
            if (copy_to_user_bytes(&ts, (void *)regs[1], sizeof(ts)) < 0) {
                regs[0] = (uint64_t)(int64_t)-EFAULT;
                break;
            }
        }
        regs[0] = 0;
        break;
    }


    case LINUX_SYS_NANOSLEEP:
        nanosleep_handler(regs);
        break;

    case LINUX_SYS_CLOCK_NANOSLEEP:
        clock_nanosleep_handler(regs);
        break;

    case LINUX_SYS_GETRLIMIT:
    case LINUX_SYS_SETRLIMIT:
    case LINUX_SYS_PRLIMIT64:
        syscall_rlimit_handler(syscall_num, regs, current);
        break;

    case LINUX_SYS_GETRUSAGE: {
        int who = (int)(int32_t)regs[0];
        /* RUSAGE_SELF=0 / RUSAGE_CHILDREN=-1 / RUSAGE_THREAD=1 */
        if (who != 0 && who != -1 && who != 1) {
            regs[0] = (uint64_t)(int64_t)-EINVAL;
            break;
        }
        if (!regs[1]) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            break;
        }
        /* 用户指针必须经 copy_to_user_bytes, 不能裸解引用 */
        uint64_t ru[18]; /* sizeof(struct rusage) == 144 */
        memset(ru, 0, sizeof(ru));
        if (who != -1 && !ks_task_cpu_times_available()) {
            regs[0] = (uint64_t)(int64_t)-ENOSYS;
            break;
        }
        if (who != -1) {
            uint64_t utime = 0, stime = 0;
            ks_current_cpu_times(&utime, &stime);

            ru[0] = utime / 1000000000ULL;
            ru[1] = (utime % 1000000000ULL) / 1000ULL;
            ru[2] = stime / 1000000000ULL;
            ru[3] = (stime % 1000000000ULL) / 1000ULL;
        }
        if (copy_to_user_bytes(ru, (void *)regs[1], sizeof(ru)) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            break;
        }
        regs[0] = 0;
        break;
    }

    case LINUX_SYS_UMASK:
        syscall_umask_handler(regs, current);
        break;

    case LINUX_SYS_PRCTL:
        syscall_prctl_handler(regs, current);
        break;

    case LINUX_SYS_SET_ROBUST_LIST:
        syscall_robust_list_handler(regs, current);
        break;

    case LINUX_SYS_GET_ROBUST_LIST:
        syscall_get_robust_list_handler(regs, current);
        break;

    case LINUX_SYS_TIMES:
        syscall_times_handler(regs, current);
        break;

    case LINUX_SYS_PERSONALITY:
        syscall_personality_handler(regs, current);
        break;

    case LINUX_SYS_MPROTECT:
        regs[0] = sys_mprotect(regs[0], regs[1], (int)regs[2]);
        break;

    case LINUX_SYS_MADVISE:
        regs[0] = (uint64_t)(int64_t)-ENOSYS;
        break;

    case LINUX_SYS_MUNMAP:
        regs[0] = sys_munmap(regs[0], regs[1]);
        break;

    case LINUX_SYS_MREMAP:
        regs[0] = sys_mremap(regs[0], regs[1], regs[2], (int)regs[3], regs[4]);
        break;

    /*
     * ks stage 1: network disabled.
     * Original cases are kept below; enable KS_ENABLE_NET to restore.
     */
#if KS_ENABLE_NET
    case LINUX_SYS_SOCKET:
        hostnet_socket_handler(regs);
        break;

    case LINUX_SYS_BIND:
        hostnet_bind_handler(regs);
        break;

    case LINUX_SYS_LISTEN:
        hostnet_listen_handler(regs);
        break;

    case LINUX_SYS_ACCEPT:
        hostnet_accept_handler(regs, false);
        break;

    case LINUX_SYS_ACCEPT4:
        hostnet_accept_handler(regs, true);
        break;

    case LINUX_SYS_CONNECT:
        hostnet_connect_handler(regs);
        break;

    case LINUX_SYS_GETSOCKNAME:
        hostnet_getsockname_handler(regs);
        break;

    case LINUX_SYS_GETPEERNAME:
        hostnet_getpeername_handler(regs);
        break;

    case LINUX_SYS_SENDTO:
        hostnet_sendto_handler(regs);
        break;

    case LINUX_SYS_RECVFROM:
        hostnet_recvfrom_handler(regs);
        break;

    case LINUX_SYS_SETSOCKOPT:
        hostnet_setsockopt_handler(regs);
        break;

    case LINUX_SYS_GETSOCKOPT:
        hostnet_getsockopt_handler(regs);
        break;

    case LINUX_SYS_SHUTDOWN:
        hostnet_shutdown_handler(regs);
        break;

    case LINUX_SYS_SENDMSG:
        hostnet_sendmsg_handler(regs);
        break;

    case LINUX_SYS_RECVMSG:
        hostnet_recvmsg_handler(regs);
        break;

    case LINUX_SYS_SOCKETPAIR:
        hostnet_socketpair_handler(regs);
        break;
#endif

    case LINUX_SYS_GETRANDOM:
        getrandom_handler(regs);
        break;

    case LINUX_SYS_BRK:
        regs[0] = (uint64_t)sys_brk((void *)regs[0]);
        break;

    case LINUX_SYS_MMAP: {
        regs[0] = sys_mmap(regs[0], regs[1], (int)regs[2], (int)regs[3], (int)regs[4], regs[5]);
        break;
    }

    /* membarrier (283 on riscv64/aarch64, 324 on x86_64):
       musl calls MEMBARRIER_CMD_REGISTER_PRIVATE_EXPEDITED at pthread_create.
       We run on a simple uniprocessor kernel with coherent shared memory,
       so just acknowledge without doing anything.
    */
    /*
     * ks stage 1: sync is filesystem-related; its cases follow FS.
     * membarrier stays available because it is not a filesystem operation.
     */
#if KS_ENABLE_FS
    case 81:  /* riscv64 / aarch64 __NR_sync */
    case 162: /* x86_64  __NR_sync */
#endif
    case 283: /* riscv64 / aarch64 __NR_membarrier */
    case 324: /* x86_64  __NR_membarrier */
        regs[0] = 0;
        break;

    /*
     * ks stage 1: filesystem operations disabled.
     * Original cases are kept below; enable KS_ENABLE_FS to restore.
     */
#if KS_ENABLE_FS
    case LINUX_SYS_LINKAT: /* riscv64/aarch64 __NR_linkat == 37 */
    case 265:              /* x86_64 __NR_linkat */
        linkat_handler(regs, current);
        break;

    case LINUX_SYS_SYMLINKAT:
        symlinkat_handler(regs, current);
        break;

    case 53: /* riscv64/aarch64 __NR_fchmodat */
        chmod_handler(regs, current, true);
        break;
    case 54: /* riscv64/aarch64 __NR_fchownat */
        chown_handler(regs, current, true);
        break;
    case 52: /* riscv64/aarch64 __NR_fchmod */
        fchmod_handler(regs, current);
        break;
    case 55: /* riscv64/aarch64 __NR_fchown */
        fchown_handler(regs, current);
        break;

    /* x86_64 的独立 chmod/fchmod/chown/fchown（翻译成内部伪号） */
    case LINUX_SYS_CHMOD:
        chmod_handler(regs, current, false);
        break;
    case LINUX_SYS_FCHMOD:
        fchmod_handler(regs, current);
        break;
    case LINUX_SYS_CHOWN:
        chown_handler(regs, current, false);
        break;
    case LINUX_SYS_FCHOWN:
        fchown_handler(regs, current);
        break;
#endif

    case 103:   /* riscv64/aarch64 __NR_setitimer */
    case 102: { /* riscv64/aarch64 __NR_getitimer */
        regs[0] = (uint64_t)(int64_t)-ENOSYS;
        break;
    }

    /*
       riscv64 的编号（aarch64 相同）：
         122 = sched_setaffinity
         123 = sched_getaffinity

       之前这两个写反了：用户态调 setaffinity 实际走到 getaffinity，
       把 128 字节掩码写进 cpu_set_t 并返回 len=128；tcm-probe 里
       看到的 "pin failed rc=128 errno=0" 就是这个。这里一并修正，
       并让 setaffinity 真正记录目标核（调度器在任务阻塞/唤醒时按
       cpu_affinity 入队；用户态再 sleep 一下即可完成迁移）。
    */
    case 122:   /* __NR_sched_setaffinity */
    case 123: { /* __NR_sched_getaffinity */
        regs[0] = (uint64_t)(int64_t)-ENOSYS;
        break;
    }

    /*
     * ks stage 1: filesystem/xattr operations disabled.
     * Original cases are kept below; enable KS_ENABLE_FS to restore.
     */
#if KS_ENABLE_FS
    case 0x7FFFFF00ULL: /* xattr stub：没有 xattr 存储 */
        regs[0] = (uint64_t)(int64_t)-ENOTSUP;
        break;

    /* aarch64/riscv64 的 xattr 号段 5..14（setxattr/getxattr/listxattr...）。
       内核没有 xattr 存储：返回 ENOTSUP，让 shutil.copystat 忽略；
       返回 ENOSYS 会让 setuptools 的 copytree 直接失败。
       注意：这组号在 x86_64 上会先被 x86_translate_syscall 翻译掉，
       不会落到这里。 */
    case 5:
    case 6:
    case 7:
    case 8:
    case 9:
    case 10:
    case 11:
    case 12:
    case 13:
    case 14:
        regs[0] = (uint64_t)(int64_t)-ENOTSUP;
        break;

    case 88: /* riscv64/aarch64 __NR_utimensat
                （x86_64 的 symlink 也是 88，翻译表会先把它拦掉） */
        utimensat_handler(regs, current);
        break;

    case 40: /* riscv64/aarch64 __NR_mount（x86 165 翻译到此） */
        mount_handler(regs, current);
        break;

    case 39: /* riscv64/aarch64 __NR_umount2（x86 166 翻译到此） */
        umount2_handler(regs, current);
        break;

    case 227: /* riscv64/aarch64 __NR_msync */
        regs[0] = 0;
        break;
#endif

    case 258: /* riscv64 __NR_riscv_hwprobe: let libc fall back quietly. */
        regs[0] = (uint64_t)(int64_t)-ENOSYS;
        break;

    case 259: /* riscv64 __NR_riscv_flush_icache */
        regs[0] = 0;
        break;

    /*
     * ks stage 1: filesystem operations disabled.
     * Original statfs/fstatfs cases are kept below.
     */
#if KS_ENABLE_FS
    case 43:    /* riscv64/aarch64 __NR_statfs */
    case 44:    /* riscv64/aarch64 __NR_fstatfs */
    case 137:   /* x86_64 __NR_statfs */
    case 138: { /* x86_64 __NR_fstatfs */
        hostfs_statfs_handler(regs, syscall_num);
        break;
    }
#endif

    default:
        /*
           FS/NET 被 KS_ENABLE_* 关闭时，对应 case 不编入，也会落到这里。
           这些子系统入口当前返回 ENOSYS；后续会用显式 disabled 表项替代。

           连分类都没有 —— 说明内核确实缺这个入口(例如 clock_getres=229,
           LTP 的 tst_clocks 探测到就直接 TCONF)。这是"缺一个 syscall"的
           警告, 不是内核错误: 用户态探测(busybox 启动时会试一批调号)本来
           就会打到不存在的号, 所以 WARN_ONCE 只提示一次。
        */
        KLOG_WARN_ONCE("[syscall] Unknown syscall: %llu\n", syscall_num);
        regs[0] = (uint64_t)(int64_t)-ENOSYS;
        break;
    }

    /*
       Host-backed mode has no per-task sc_entry/stime fields. Measure the
       in-library syscall duration for the host latency callback instead.
    */
    if (trace_sc) {
        uint64_t now_ns = kernel_get_ns();
        uint64_t dur_ns = (now_ns > syscall_start_ns) ? (now_ns - syscall_start_ns) : 0;
        ks_syscall_latency(dur_ns, (uint32_t)syscall_num);
    }

    /* 回填环形缓冲里的返回值。不返回的 syscall(execve/exit)走不到这里,
       那条记录会一直保持"待返回"哨兵 —— dump 时显示成 "= ?", 本身就是信息。
    */
    syscall_trace_exit((int64_t)regs[0]);

    if (trace_sc) {
        KLOG_SYSCALL("[strace] pid=%u %s => 0x%llx (%lld)\n", trace_tid, syscall_trace_name(syscall_num), regs[0],
                     (int64_t)regs[0]);
    }

    ks_abi_set_ret(frame, regs[0]);

    /* 在返回用户态前投递 pending 信号
       注意：必须在 ks_abi_set_ret 之后调用,
       这样 sigframe 里保存的帧已含有正确的 syscall 返回值。

       Stage 4B: 信号策略仍属于原始 avatar-next core。host-backed 模式下
       kernel/linux/core 不编译，宿主在 syscall 返回路径自行处理 pending 信号。
    */
    if (ks_current_is_user_process())
        deliver_pending_signals(NULL, frame);
}

/* ── 具体系统调用实现 ──────────────────────────────────────────── */

/* 一次 console write 最多搬多少字节到内核栈上(栈上缓冲, 别开太大) */
#define SYS_WRITE_MAX 512

int64_t sys_write(const char *str, uint64_t len)
{
    if (str == NULL)
        return -1;
    if (len == 0)
        return 0;
    if (len > SYS_WRITE_MAX)
        len = SYS_WRITE_MAX;

    /*
       注意： str 来自 regs[], 是用户指针 —— 必须先经 copy_from_user_bytes
       落进内核缓冲再输出, 绝不能裸解引用(用户传个非法地址就是内核态
       #PF → 异常处理的 while(1) hlt → 整机挂死, LTP 实测踩过,
       见 CLAUDE.md「用户指针」那条规则)。

       host-backed 模式走 host log write callback（Stage 4C host port），native
       模式保留原始 klog_write；库不直接持锁或操作 UART。
    */
    char kbuf[SYS_WRITE_MAX];
    if (copy_from_user_bytes(str, kbuf, len) < 0)
        return -1;

    if (ks_log_write(kbuf, (uint64_t)len) < 0)
        return -ENOSYS;
    return (int64_t)len;
}

int64_t sys_yield(void)
{
    if (ks_yield_current() < 0)
        return -1;
    return 0;
}

int64_t sys_getpid(void)
{
    /* 私有 ABI 历史语义是返回线程 ID；Linux getpid 在 proc_ids_handler 中返回 tgid。 */
    if (!ks_task_identity_available())
        return -1;
    return (int64_t)ks_current_tid();
}

int64_t sys_sleep(uint64_t ms)
{
    if (ms == 0)
        return 0;

    ks_delay_ms((uint32_t)ms);
    return 0;
}

int64_t sys_read(char *buf, uint64_t len)
{
    if (buf == NULL || len == 0) {
        return -1;
    }
    return 0;
}

int64_t sys_open(const char *pathname, int flags, int mode)
{
    (void)flags;
    (void)mode;
    /* 返回失败是"未实现"的正确行为, 不是错误；但"缺哪些"正是 bring-up
       想知道的清单, 而 shell 会高频调用它 —— 所以 WARN + 只说一次。
    */
    KLOG_WARN_ONCE("[syscall] open('%s') not implemented\n", pathname);
    return -1;
}

int64_t sys_close(int fd)
{
    KLOG_WARN_ONCE("[syscall] close(%d) not implemented\n", fd);
    return -1;
}

/* ext4 镜像的 superblock write_time 作为墙上时钟基准；由 fs_init() 设置。
   没有 RTC，开机时 kernel_get_ns() 从 0 开始，直接返回会让 TLS 证书
   "not yet valid"（pip/requests 的 HTTPS 全挂）。 */
uint64_t sys_realtime_sec(void)
{
    return g_wall_time_base_s + kernel_get_ns() / 1000000000ULL;
}

void sys_set_wall_time_base(uint32_t sec)
{
    g_wall_time_base_s = sec;
}

int64_t sys_gettimeofday(struct timeval *tv, void *tz)
{
    (void)tz;

    /*
       tv 是用户指针，必须经 copy_to_user_bytes 写回 —— 直接 tv->tv_sec
       会让用户传 (void *)-1 时内核态 #PF，整机挂死(见 CLAUDE.md 的用户
       指针规则)。tv == NULL 是合法调用(只查询时区)；本内核没有时区。
    */
    if (tv) {
        uint64_t ns = kernel_get_ns() + g_wall_time_base_s * 1000000000ULL;
        struct timeval ktv;

        ktv.tv_sec = (long)(ns / 1000000000ULL);
        ktv.tv_usec = (long)((ns % 1000000000ULL) / 1000ULL);
        if (copy_to_user_bytes(&ktv, tv, sizeof(ktv)) < 0)
            return -EFAULT;
    }
    return 0;
}
