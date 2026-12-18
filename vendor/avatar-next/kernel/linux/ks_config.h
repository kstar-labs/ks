/*
   ks feature gates.

   这些宏控制 syscall 库的子系统入口；原始 syscall 代码保留在
   #if KS_ENABLE_* 块里，后续打开时不需要从零重加代码。

   0: 子系统在 syscall 入口返回 ENOSYS / 走 host port；
   1: 编译原始入口和实现。
*/
#ifndef KERNEL_LINUX_KS_CONFIG_H
#define KERNEL_LINUX_KS_CONFIG_H

#ifndef KS_ENABLE_AVATAR_ABI
/*
   1: 保留 avatar-next 私有 SYS_* 号段(0x4000..0x5fff);
   0: 只保留 Linux syscall 号，私有入口落 default ENOSYS。
*/
#define KS_ENABLE_AVATAR_ABI 0
#endif

#ifndef KS_ENABLE_NATIVE_TASK
/*
   1: 编译 avatar-next kernel/linux/core（task_t/信号/futex/进程生命周期）。
   0: 排除整个 core 目录，使用 ks_host_core.c 的最小 host-backed 实现。
 */
#define KS_ENABLE_NATIVE_TASK 0
#endif

#ifndef KS_ENABLE_FS
/* 文件 / fd / poll / epoll 等 Linux 文件描述符入口。当前实现由宿主
   file/fd ops 提供；NATIVE_FS=1 时改走原始 avatar-next fs/io 代码。 */
#define KS_ENABLE_FS 1
#endif

#ifndef KS_ENABLE_NATIVE_FS
/* 原始 kernel/linux/fs + io 实现（依赖 native task、native mm 和 VFS/ext4
   头）。Stage 7 的 host-backed FS 默认使用宿主 file/fd ops；原始实现保留。 */
#define KS_ENABLE_NATIVE_FS 0
#endif

#ifndef KS_ENABLE_MM
/* 原生 mm 实现（mm/brk.c、mm/mmap.c）；0 时内存 syscall 走 host memory ops。 */
#define KS_ENABLE_MM 0
#endif

#ifndef KS_ENABLE_NET
/* socket / ksocket / lwIP 入口。0 时 socket 系列 syscall 不编译。 */
#define KS_ENABLE_NET 0
#endif

#ifndef KS_ENABLE_NATIVE_NET
/* 原始 kernel/linux/net（ksocket/VFS socket 文件）实现。
   0 且 NET=1 时走 ks_host_net.c 的宿主 network ops。 */
#define KS_ENABLE_NATIVE_NET 0
#endif

#ifndef KS_MAX_CPUS
/* syscall_trace 的静态 per-CPU 环上限；宿主可在编译参数里覆盖。 */
#define KS_MAX_CPUS 16
#endif

#ifndef KS_ENABLE_PROC_CREATE
/* clone / fork / vfork。native 模式走 kernel/linux/core；host 模式走宿主
   task ops 的 clone_current（当前仅 fork 语义，不含 CLONE_VM 线程）。 */
#define KS_ENABLE_PROC_CREATE 0
#endif

#ifndef KS_ENABLE_EXEC
/* execve / execveat。native 走 kernel/linux/exec；host 模式走宿主
   task ops 的 exec_current（当前 host 入口只接 execve）。 */
#define KS_ENABLE_EXEC 0
#endif

/* 当前阶段显式的阶段依赖：开启子系统时必须同时开启它依赖的基础设施。 */
#if KS_ENABLE_MM && !KS_ENABLE_NATIVE_TASK
#error "KS_ENABLE_MM requires KS_ENABLE_NATIVE_TASK"
#endif
#if KS_ENABLE_NATIVE_FS && !KS_ENABLE_FS
#error "KS_ENABLE_NATIVE_FS requires KS_ENABLE_FS"
#endif
#if KS_ENABLE_NATIVE_FS && !KS_ENABLE_NATIVE_TASK
#error "KS_ENABLE_NATIVE_FS requires KS_ENABLE_NATIVE_TASK"
#endif
#if KS_ENABLE_NATIVE_FS && !KS_ENABLE_MM
#error "KS_ENABLE_NATIVE_FS requires KS_ENABLE_MM"
#endif
#if KS_ENABLE_MM && KS_ENABLE_FS && !KS_ENABLE_NATIVE_FS
#error "native MM with FS enabled requires KS_ENABLE_NATIVE_FS"
#endif
#if KS_ENABLE_NET && !KS_ENABLE_FS
#error "KS_ENABLE_NET requires KS_ENABLE_FS"
#endif
#if KS_ENABLE_NATIVE_NET && !KS_ENABLE_NET
#error "KS_ENABLE_NATIVE_NET requires KS_ENABLE_NET"
#endif
#if KS_ENABLE_NATIVE_NET && !KS_ENABLE_NATIVE_TASK
#error "KS_ENABLE_NATIVE_NET requires KS_ENABLE_NATIVE_TASK"
#endif
#if KS_ENABLE_PROC_CREATE && !KS_ENABLE_FS
#error "KS_ENABLE_PROC_CREATE requires KS_ENABLE_FS"
#endif
#if KS_ENABLE_PROC_CREATE && KS_ENABLE_NATIVE_TASK && \
    !KS_ENABLE_MM
#error "native PROC_CREATE requires KS_ENABLE_MM"
#endif
#if KS_ENABLE_EXEC && !KS_ENABLE_FS
#error "KS_ENABLE_EXEC requires KS_ENABLE_FS"
#endif
#if KS_ENABLE_EXEC && KS_ENABLE_NATIVE_TASK && \
    !KS_ENABLE_MM
#error "native EXEC requires KS_ENABLE_MM"
#endif

#endif /* KERNEL_LINUX_KS_CONFIG_H */
