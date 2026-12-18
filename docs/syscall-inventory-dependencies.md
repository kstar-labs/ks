> 历史快照：分析基准是 `kt-demo` HEAD `95eb9d3`，早于独立库的 Stage 10A。
> 当前 0.2.1 的 file metadata/statfs host ops 和 syscall 覆盖计数见
> [stage10a-file-metadata.md](stage10a-file-metadata.md)；本文保留 kt-demo
> 集成期的接入/缺口证据。

# syscall 接入数量与 libsyscall 依赖梳理

分析基准：HEAD `95eb9d3`，当前 x86_64 `kt-demo` 的 host-backed 配置：

```text
SYSCALL_LAB_ENABLE_FS=1
SYSCALL_LAB_ENABLE_PROC_CREATE=1
SYSCALL_LAB_ENABLE_EXEC=1
SYSCALL_LAB_ENABLE_NET=1
SYSCALL_LAB_ENABLE_NATIVE_TASK=0
SYSCALL_LAB_ENABLE_NATIVE_FS=0
SYSCALL_LAB_ENABLE_NATIVE_NET=0
SYSCALL_LAB_ENABLE_MM=0
SYSCALL_LAB_ENABLE_AVATAR_ABI=0
```

本文把“接入”拆成三层，避免把桩也算成可用实现：

1. **翻译层**：x86_64 raw syscall 号有显式 `x86_translate_syscall()` 分支；
2. **分发层**：翻译后的内部号在主 `switch` 中有 handler/case；
3. **demo 宿主层**：handler 在当前 host ops 注册和已有实现下，能走到可用路径。

## 1. 数量结论

| 口径 | 数量 |
|---|---:|
| 当前 `kt-demo` 显式翻译的 x86_64 raw syscall | **168** |
| 其中能进入主 switch 的 handler body | **142** |
| 显式翻译但落在桩/sentinel（不提供有效语义） | **26** |
| 有 handler 但当前无条件 ENOSYS，或缺少所需 host op | **40** |
| 当前 demo 有可用实现路径（含部分语义） | **102** |
| 库内部主 switch 显式 case label | **158**（126 handler label + 32 桩 label，另有 default） |
| 本机 `/usr/include/x86_64-linux-gnu/asm/unistd_64.h` 的 `__NR_*` 总数 | 373（仅为参照，版本比项目新） |

结论：**当前 demo 真正接入 x86_64 Linux syscall 的显式翻译是 168 个；按现有 host 实现筛选后，约 102 个有可用路径，另有 40 个到达 handler 但当前失败、26 个是显式桩。** 这 102 个中不少只实现了最小语义（见第 5 节）。

### 1.1 独立库默认配置的对照

`syscall-lab` 默认配置只开 `FS=1`，`PROC_CREATE/EXEC/NET` 都是 0。同一次分析结果：

| 口径 | kt-demo 配置 | standalone 默认 |
|---|---:|---:|
| 显式翻译 raw | 168 | 168 |
| 到 handler raw | 142 | 122 |
| 显式桩 raw | 26 | 25 |
| raw 目标 case 被功能门裁掉 | 0 | 21 |
| 主 switch 显式 label | 158 | 139 |

被裁掉的 21 个 raw 主要是 socket 族 41–55、`accept4`、clone/fork/vfork、execve、execveat 等；这是 `NET/PROC_CREATE/EXEC` 关闭的直接结果。

## 2. 26 个显式桩 raw

这些 raw 有翻译分支，但主 switch 只返回固定结果，或走 STUB sentinel：

```text
msync madvise getitimer setitimer link symlink statfs fstatfs sync
setxattr lsetxattr fsetxattr getxattr lgetxattr fgetxattr
listxattr llistxattr flistxattr removexattr lremovexattr fremovexattr
waitid linkat execveat membarrier rseq
```

返回值并不全是 ENOSYS：

- xattr 12 条：ENOTSUP；
- `link`/`linkat`：EPERM；
- `msync`、`sync`、`membarrier`：无操作返回 0；
- `symlink`：显式 ENOSYS；
- 其余多为 ENOSYS。
- `madvise` 当前映射到内部号后返回 ENOSYS；`getitimer`/`setitimer` 同理。

## 3. 40 个“有 handler 但当前不可用”raw

### 3.1 当前缺少 host op（6）

`host/host_fs.c` 的 `g_host_fs_ops` 没有注册 `unlinkat`、`renameat2`：

```text
rmdir unlink unlinkat rename renameat renameat2
```

这些 handler 在 `g_file_ops->unlinkat/renameat2 == NULL` 时返回 ENOSYS。host_fs.c 目前也没有实现这两个 file op，所以这不是单点注册遗漏，而是 host 侧能力缺失。

### 3.2 无条件 ENOSYS 的 file handler（15）

```text
readlink readlinkat
sendfile readahead
mknod mknodat
chmod fchmod chown fchown fchmodat fchownat
utimensat mount umount2
```

这些 handler 在 `syscall_host_fs.c` 中直接 `hostfs_enosys()`；host 未定义对应 file op。

### 3.3 无条件 ENOSYS 的 task/identity/signal handler（17）

```text
setuid setgid setresuid getresuid setresgid getresgid
setpgid getpgrp getpgid setsid getsid
getgroups setgroups
personality sigaltstack
set_robust_list get_robust_list
```

`proc_ids_handler()` 只处理 `getpid/getppid/getuid/geteuid/getgid/getegid/gettid/set_tid_address`，其余 set* 和进程组 ID 走 default ENOSYS；`syscall_groups_handler()`、`syscall_personality_handler()`、`sigaltstack_handler()`、robust-list handler 本身就是 ENOSYS。

### 3.4 依赖缺失 host op（2）

- `getrusage`：当前 demo 没注册 `current_cpu_times`，`who=0/1` 会返回 ENOSYS；
- `reboot`：当前 demo 没注册 system `reboot`/`shutdown`，handler 调 `syscall_lab_reboot()` 得到 ENOSYS。

## 4. host ops 契约与 demo 注册

`syscall_host.h` 一共定义 **95** 个宿主函数指针；当前 demo 注册 **85**，缺 **10**。

| ops | 契约 | demo 注册 | 缺失 |
|---|---:|---:|---|
| memory | 15 | 12 | total_pages, free_pages, sigret_page |
| system | 8 | 5 | syscall_latency, reboot, shutdown |
| log | 3 | 2 | vformat |
| task | 27 | 26 | current_cpu_times |
| file | 27 | 25 | unlinkat, renameat2 |
| net | 15 | 15 | 无 |
| **合计** | **95** | **85** | **10** |

注册入口：

- `host/user_mode.c:user_syscall_host_init()`：memory / system / task / log；
- `host/host_fs.c:host_fs_register()`：file / net，并初始化 ramfs 和 `/ext4/` lwext4 后端。

缺失的直接后果：

- `sysinfo` 能返回，但 `totalram/freeram` 为 0（`total_pages/free_pages` 缺失）；
- `sigret_page` 缺失：用户 handler 未显式提供 `sa_restorer` 时，库没有固定蹦床页；
- `getrusage(RUSAGE_SELF/THREAD)` 返回 ENOSYS；`times` 仍能返回 tick，但 CPU 时间字段依赖缺失的 op；
- `reboot` 返回 ENOSYS；`shutdown` 同理；
- `syscall_latency` 缺失只影响性能回调；
- `vformat` 缺失影响 syscall trace 的格式化渲染；
- `unlinkat/renameat2` 缺失使 6 个文件 syscall 失败。

## 5. libsyscall 的依赖结构

### 5.1 严格库依赖（库内部直接依赖）

```text
user memory copy / range check          -> memory ops（几乎所有用户指针 handler）
memory brk/mmap/mprotect/munmap/mremap   -> memory ops
file/fd/poll/epoll/pipe/ioctl             -> file ops
socket family                             -> net ops
process / clone / wait / exec             -> task ops
signal / futex / rlimit / prctl / umask   -> task ops
clock / uptime / CPU / reboot             -> system ops
日志 / trace                              -> log ops（vprintf/write 可用，vformat 可选）
```

此外，库自身依赖：

- `arch.h`、`syscall_abi.h`、`trap_frame_t` 等宿主 shim；
- `syscall_host.h` 的 95 个函数指针与 signal state/policy 结构体；
- 配置宏：`syscall_lab_config.h` 的 FS/PROC_CREATE/EXEC/NET/NATIVE_*/MM/AVATAR_ABI；
- 自由编译环境：`-nostdinc`、freestanding、无 libc；当前 demo 通过 `host/syscall_lab/include` 和 `host/include` 提供类型/异常/arch shim。

**库本身不直接依赖 kt、km 或 lwext4。** 这些只出现在 demo 的 host 实现里：

```text
host/user_mode.c   -> kt（任务/调度/等待/时间/TLS） + km（页表/物理页/TLB）
host/host_fs.c     -> 全局 ramfs/pipe/eventfd/epoll/socket 池
host/ext4_backend.c -> lwext4
```

因此换宿主时，真正需要替换的是 6 组 host ops 的实现（以及 arch/trap shim），不是库内 handler。

### 5.2 当前 demo 的执行链

```text
user/demo_user.c
  -> x86 syscall entry (host/arch/x86_64/user.S, trap.c, kt task switch)
  -> syscall_handler()
     -> x86_translate_syscall()
     -> 主 switch
        -> syscall_host_core.c      进程/信号/futex/rlimit/uname/time 等
        -> syscall_host_fs.c        FS/fd/poll/epoll/eventfd/pipe/ioctl
        -> syscall_host_net.c       socket 族
        -> pmap_compat.c            arch_prctl/getrandom
     -> syscall_host_{memory,system,task,log}.c   host ops 包装
  -> host/user_mode.c / host/host_fs.c            host ops 实现
  -> kt / km / lwext4                             demo 内核资源
```

### 5.3 功能门的依赖

- `NET=1` 必须 `FS=1`（socket fd 走 host fd 表）；
- `PROC_CREATE=1`、`EXEC=1` 必须 `FS=1`（fork 复制 fd、exec 读取文件）；
- `NATIVE_FS=1` 需要 `NATIVE_TASK=1` 和 `MM=1`；
- `NATIVE_NET=1` 需要 `NATIVE_TASK=1`；
- `NATIVE_TASK=1` 时才编译 avatar-next `kernel/linux/core`，否则使用 `syscall_host_core.c` 的最小 host 实现；
- `NATIVE_TASK=0` 时 signal/futex 由 host task ops 支撑；
- `MM=0` 时 brk/mmap 走 host memory ops，不编译原生 `mm/brk.c`、`mm/mmap.c`。

## 6. 当前 demo 测试覆盖与依赖盲点

demo 的 kt-demo 测试闭环覆盖了：

- FS/ramfs/ext4、openat/read/write/close/fstat/lseek、fcntl/getdents64；
- pipe/poll/readv/writev、eventfd/select、epoll、TTY ioctl；
- brk/mmap/munmap、mprotect/mremap、file-backed mmap、MAP_SHARED writeback；
- fork/wait4、execve、clone thread、futex、signal、per-thread mask；
- rlimit/umask/prctl/times、RLIMIT_NOFILE/AS/DATA；
- AF_UNIX、loopback TCP/UDP、sendmsg/recvmsg、sockopt、MSG_PEEK/TRUNC/WAITALL、SCM_RIGHTS。

当前测试没有闭环验证（或只弱验证）的点：

- `unlink/rmdir/rename`（host op 缺失）；
- `readlink`、`mknod`、`utimensat`、`mount/umount`、chmod/chown 族；
- `getrusage`（`current_cpu_times` 缺失；测试只在 `times` 中检查 tick 范围，没有检查 CPU 时间）；
- `sysinfo`（memory info ops 缺失）；
- `setuid/setgid/groups/进程组`（handler 直接 ENOSYS）；
- `sigaltstack`、robust-list、`personality`；
- `reboot/shutdown`；
- 很多显式桩：xattr、itimer、link/linkat、waitid、execveat、statfs、sync 等。

另外一个需要确认的翻译表问题是：x86_64 raw `187` 是 `readahead`，当前 `x86_translate_syscall()` 把它映射到 `LINUX_SYS_SENDFILE`（与 raw 40 共用 sendfile handler）；这不是正常的 Linux ABI 对应关系，建议核对原始目标。

## 7. 建议的下一步

如果目标是让 libsyscall 在另一个宿主上最小可用：

1. 先实现 memory copy/range + system monotonic + task identity/current + log；
2. 再按需接 task（clone/wait/exec/signal/futex）或 file/net；
3. 不需要 kt/km/lwext4 才能编译或运行纯 ABI/内存/时间路径。

如果目标是继续跑当前 demo 的 BusyBox/LTP 类用户态：

1. 补 host_fs 的 `unlinkat`/`renameat2`，至少恢复 6 个文件 syscall；
2. 补 `current_cpu_times` 与 memory `total_pages/free_pages`，补 `sigret_page` 或明确要求用户提供 restorer；
3. 视需求补 `readlinkat`、`utimensat`、`statfs/fstatfs`、`setuid/gid/groups` 等；
4. 修正 raw 187 `readahead` 的翻译映射；
5. 建议增加一个类似 `tools/check_missing.py` 的 syscall 覆盖检查，至少统计：
   - 显式翻译 raw 数；
   - 落入 handler/桩的 raw 数；
   - host ops 注册数；
   - 缺 op 导致的 ENOSYS 列表。
