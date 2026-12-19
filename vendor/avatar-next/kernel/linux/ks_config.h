/*
   ks feature gates.

   This library is host-only: the native kernel implementations have been
   removed. These macros control which Linux ABI subsystem frontends are
   compiled; all actual process/memory/file/network objects are provided by
   the host through ks_host_*_ops.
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

#ifndef KS_ENABLE_FS
/* 文件 / fd / poll / epoll 等 Linux 文件描述符入口，由宿主 file/fd ops 提供。 */
#define KS_ENABLE_FS 1
#endif

#ifndef KS_ENABLE_NET
/* socket 系列入口；由宿主 network ops 提供。 */
#define KS_ENABLE_NET 0
#endif

#ifndef KS_MAX_CPUS
/* syscall_trace 的静态 per-CPU 环上限；宿主可在编译参数里覆盖。 */
#define KS_MAX_CPUS 16
#endif

#ifndef KS_ENABLE_PROC_CREATE
/* clone / fork / vfork，走宿主 task ops 的 clone_current。 */
#define KS_ENABLE_PROC_CREATE 0
#endif

#ifndef KS_ENABLE_EXEC
/* execve / execveat，走宿主 task ops 的 exec_current。 */
#define KS_ENABLE_EXEC 0
#endif

/* 需要文件描述符入口的子系统依赖 FS。 */
#if KS_ENABLE_NET && !KS_ENABLE_FS
#error "KS_ENABLE_NET requires KS_ENABLE_FS"
#endif
#if KS_ENABLE_PROC_CREATE && !KS_ENABLE_FS
#error "KS_ENABLE_PROC_CREATE requires KS_ENABLE_FS"
#endif
#if KS_ENABLE_EXEC && !KS_ENABLE_FS
#error "KS_ENABLE_EXEC requires KS_ENABLE_FS"
#endif

#endif /* KERNEL_LINUX_KS_CONFIG_H */
