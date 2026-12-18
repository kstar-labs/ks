> 历史说明：这是独立工程之前、位于 `task_lab_demo/kt-demo/syscall-lab`
> 内的原始 README，保留为阶段和历史证据。当前入口见 [README.md](README.md)。

# syscall-lab

这是从 avatar-next 直接拷入的 **Linux syscall / Linux ABI 模块**，目标是先把它当成一个库来裁剪和对接，再在 x86 `kt-demo` 里逐步接入。

当前处于 **Stage 8Q/9I（Stage 7 核心完成、Stage 8 进行中、Stage 9 进行中）**：库已经可以 standalone 编译成
`build/libsyscall.a`，并在 fake x86_64 host 上跑通 179 项 syscall smoke check；
同时已以 host-backed 模式接入 x86 `kt-demo`，file syscall 通过 host file/fd port
和 console/ramfs 后端工作。Stage 7C 已在宿主侧接入 lwext4，提供挂载到 `/ext4/`
的 RAM blockdev ext4 文件系统。Stage 7B 核心已实现 `readv/writev`、
`pread64/pwrite64`、`pipe2`、`poll/ppoll`、`select/pselect6`、`fcntl`、
`getdents64`、`eventfd2`、`epoll` 与最小 TTY ioctl；信号 `EINTR`、fcntl
文件锁和目录 dirfd 等增强留到后续阶段。

- 阶段路线见 [ROADMAP.md](ROADMAP.md)；
- **阶段完成汇总**见 [docs/final-status.md](docs/final-status.md)；
- **syscall 接入数量与 libsyscall 依赖梳理**见
  [docs/syscall-inventory-dependencies.md](docs/syscall-inventory-dependencies.md)；
- Stage 9I 进展见 [docs/stage9i-msg-waitall.md](docs/stage9i-msg-waitall.md)；
- Stage 8Q 进展见 [docs/stage8q-rlimit-as-data.md](docs/stage8q-rlimit-as-data.md)；
- Stage 8P 进展见 [docs/stage8p-shared-mmap.md](docs/stage8p-shared-mmap.md)；
- Stage 8O 进展见 [docs/stage8o-file-mmap.md](docs/stage8o-file-mmap.md)；
- Stage 8N 进展见 [docs/stage8n-per-thread-mask.md](docs/stage8n-per-thread-mask.md)；
- Stage 9H 进展见 [docs/stage9h-cross-scm-rights.md](docs/stage9h-cross-scm-rights.md)；
- Stage 9G 进展见 [docs/stage9g-scm-rights.md](docs/stage9g-scm-rights.md)；
- Stage 9F 进展见 [docs/stage9f-msg-trunc.md](docs/stage9f-msg-trunc.md)；
- Stage 8M 进展见 [docs/stage8m-thread-signal.md](docs/stage8m-thread-signal.md)；
- Stage 8L 进展见 [docs/stage8l-sa-restart.md](docs/stage8l-sa-restart.md)；
- Stage 8K 进展见 [docs/stage8k-rlimit-umask-enforce.md](docs/stage8k-rlimit-umask-enforce.md)；
- Stage 9E 进展见 [docs/stage9e-connected-udp-peek.md](docs/stage9e-connected-udp-peek.md)；
- Stage 9D 进展见 [docs/stage9d-sendmsg-sockopt.md](docs/stage9d-sendmsg-sockopt.md)；
- Stage 9C 进展见 [docs/stage9c-host-udp.md](docs/stage9c-host-udp.md)；
- Stage 8J 进展见 [docs/stage8j-host-eintr.md](docs/stage8j-host-eintr.md)；
- Stage 9B 进展见 [docs/stage9b-host-loopback-tcp.md](docs/stage9b-host-loopback-tcp.md)；
- Stage 9A 进展见 [docs/stage9a-host-socket.md](docs/stage9a-host-socket.md)；
- Stage 8I 进展见 [docs/stage8i-host-task-policy.md](docs/stage8i-host-task-policy.md)；
- Stage 8H 进展见 [docs/stage8h-host-futex.md](docs/stage8h-host-futex.md)；
- Stage 8G 进展见 [docs/stage8g-host-thread.md](docs/stage8g-host-thread.md)；
- Stage 8F 进展见 [docs/stage8f-host-signal.md](docs/stage8f-host-signal.md)；
- Stage 8E 进展见 [docs/stage8e-host-exec.md](docs/stage8e-host-exec.md)；
- Stage 8D 进展见 [docs/stage8d-host-fork.md](docs/stage8d-host-fork.md)；
- Stage 8C 进展见 [docs/stage8c-mm-protection.md](docs/stage8c-mm-protection.md)；
- Stage 8B 进展见 [docs/stage8b-host-sleep.md](docs/stage8b-host-sleep.md)；
- Stage 8A 进展见 [docs/stage8a-user-memory.md](docs/stage8a-user-memory.md)；
- Stage 7B 进展见 [docs/stage7b-host-io.md](docs/stage7b-host-io.md)；
- Stage 7C 报告见 [docs/stage7c-lwext4.md](docs/stage7c-lwext4.md)；
- Stage 7A 报告见 [docs/stage7a-host-fs.md](docs/stage7a-host-fs.md)；
- Stage 6 报告见 [docs/stage6-kt-demo-host.md](docs/stage6-kt-demo-host.md)；
- Stage 5 报告见 [docs/stage5-standalone-build.md](docs/stage5-standalone-build.md)；
- Stage 4C 报告见 [docs/stage4c-runtime-host-port.md](docs/stage4c-runtime-host-port.md)；
- Stage 4B 报告见 [docs/stage4b-task-host-port.md](docs/stage4b-task-host-port.md)；
- Stage 4A 报告见 [docs/stage4a-system-host-port.md](docs/stage4a-system-host-port.md)；
- Stage 3 报告见 [docs/stage3-memory-host-port.md](docs/stage3-memory-host-port.md)；
- Stage 2 报告见 [docs/stage2-process-exec-fd-cut.md](docs/stage2-process-exec-fd-cut.md)；
- Stage 1 历史报告见 [docs/stage1-fs-net-disabled.md](docs/stage1-fs-net-disabled.md)；
- Stage 0 全量基线见 [docs/missing-dependencies.md](docs/missing-dependencies.md)。

## 来源

- 源仓库：`/home/ajax/Desktop/Project/Kernel/avatar-next`
- commit：见 [`vendor/avatar-next/COMMIT.txt`](vendor/avatar-next/COMMIT.txt)
- 拷贝范围：
  - `kernel/linux/**`：syscall 主分发、trace、Linux process/信号/fs/io/mm/net/exec 支持；
  - `include/linux/**`：Linux personality 的本地头；
  - `include/syscall_abi.h` 与三个架构的 `syscall_abi.h`；
  - `boot/x86_64/syscall_wrapper.S`；
  - `docs/SYSCALL_IMPLEMENTATION.md` 和 x86 syscall 栈 bugfix 记录。
- 库化新增：
  - [`vendor/avatar-next/include/syscall_host.h`](vendor/avatar-next/include/syscall_host.h)：
    host memory/system/task/log/file ops 公共接口；
  - [`vendor/avatar-next/kernel/linux/syscall_host_memory.c`](vendor/avatar-next/kernel/linux/syscall_host_memory.c)：
    host-backed 用户 copy / brk / mmap wrapper；
  - [`vendor/avatar-next/kernel/linux/syscall_host_system.c`](vendor/avatar-next/kernel/linux/syscall_host_system.c)：
    host-backed 时间 / CPU / 平台 / RT wrapper；
  - [`vendor/avatar-next/kernel/linux/syscall_host_task.c`](vendor/avatar-next/kernel/linux/syscall_host_task.c)：
    host-backed 当前 task 身份 / TLS / exit / yield wrapper；
  - [`vendor/avatar-next/kernel/linux/syscall_host_core.c`](vendor/avatar-next/kernel/linux/syscall_host_core.c)：
    native core 关闭时的最小 host-backed handler；
  - [`vendor/avatar-next/kernel/linux/syscall_host_log.c`](vendor/avatar-next/kernel/linux/syscall_host_log.c)：
    host 日志/控制台 port；
  - [`vendor/avatar-next/kernel/linux/syscall_host_fs.c`](vendor/avatar-next/kernel/linux/syscall_host_fs.c)：
    host-backed file/fd syscall 前端（Stage 7A）；
  - [`vendor/avatar-next/kernel/linux/syscall_host_fs.h`](vendor/avatar-next/kernel/linux/syscall_host_fs.h)：
    内部 host FS helper 声明；
  - [`vendor/avatar-next/include/fs/kernel_stat.h`](vendor/avatar-next/include/fs/kernel_stat.h)：
    从 avatar-next 拷入的 Linux ABI stat/dirent layout；
  - [`vendor/avatar-next/include/syscall_lab_log.h`](vendor/avatar-next/include/syscall_lab_log.h)：
    库内 KLOG 兼容宏，转发到 host log ops；
  - [`vendor/avatar-next/include/syscall_lab_arg.h`](vendor/avatar-next/include/syscall_lab_arg.h)：
    compiler va_list 兼容层；
  - [`vendor/avatar-next/include/syscall_lab_string.h`](vendor/avatar-next/include/syscall_lab_string.h)：
    host C runtime 的 `memcpy`/`memset`/`strlen` 契约；
  - [`vendor/avatar-next/include/syscall_lab.h`](vendor/avatar-next/include/syscall_lab.h)：
    公共 convenience header；
  - [`vendor/avatar-next/kernel/linux/syscall_lab_config.h`](vendor/avatar-next/kernel/linux/syscall_lab_config.h)：
    阶段开关；
  - [`tests/fake_host`](tests/fake_host)：
    x86_64 架构头契约、host ops 实现和 syscall smoke test。

之所以一次拷了整个 `kernel/linux`，是因为 `kernel/linux/syscall.c` 的主 switch 直接调用 `core/`、`fs/`、`io/`、`mm/`、`net/` 和 `exec/` 里的实现，单独拷 `syscall.c` 无法构成可用的 syscall 库。

## 模块开关与依赖盘点

开关在
[`vendor/avatar-next/kernel/linux/syscall_lab_config.h`](vendor/avatar-next/kernel/linux/syscall_lab_config.h)：

```c
#define SYSCALL_LAB_ENABLE_AVATAR_ABI    0  /* 私有 SYS_* 号段 */
#define SYSCALL_LAB_ENABLE_NATIVE_TASK  0  /* kernel/linux/core: task/signal/futex/process */
#define SYSCALL_LAB_ENABLE_FS           1  /* file/fd syscall 前端 */
#ifndef SYSCALL_LAB_ENABLE_NATIVE_FS
#define SYSCALL_LAB_ENABLE_NATIVE_FS    0  /* 原始 fs + io 实现（保留） */
#endif
#define SYSCALL_LAB_ENABLE_MM           0  /* native mm/brk.c + mm/mmap.c */
#define SYSCALL_LAB_ENABLE_NET          0  /* net（kt-demo 启用为 1） */
#ifndef SYSCALL_LAB_ENABLE_NATIVE_NET
#define SYSCALL_LAB_ENABLE_NATIVE_NET   0  /* 原始 ksocket/VFS socket（保留） */
#endif
#define SYSCALL_LAB_ENABLE_PROC_CREATE  0  /* clone/fork/vfork（host 模式走 host clone op） */
#define SYSCALL_LAB_ENABLE_EXEC         0  /* execve/execveat（host 模式走 host exec op） */
```

对应 include、case 和函数体用 `#if` 保留。当前 `SYSCALL_LAB_ENABLE_FS=1` 是
host-backed file syscall 前端：VFS/fd/ext4 目录不进入 active library，文件 handler
在 `syscall_host_fs.c` 中调用 host file/fd ops。原始 avatar-next fs/io 代码仍保留，
由 `SYSCALL_LAB_ENABLE_NATIVE_FS` 选择，但当前 standalone 构建尚未接入。

Stage 7B 的核心文件/事件入口已接入；信号唤醒/`EINTR`、fcntl 文件锁和
ext4 目录 dirfd 等增强留到后续阶段。原生 mm 关闭时，
`brk/sbrk/mmap/munmap/mprotect/mremap` 由 host memory ops 提供；kt-demo
注册了全部六个回调（mprotect/mremap 在 Stage 8C 补齐）。
flag 依赖由配置头的 `#error`
固定：`NATIVE_FS -> FS + NATIVE_TASK + MM`、native `MM` 与 `FS` 同时启用要求
`NATIVE_FS`、`NET -> FS`、`NATIVE_NET -> NET + NATIVE_TASK`、
`PROC_CREATE -> FS`（native 模式另需 `NATIVE_TASK + MM`）、`EXEC -> FS`
（native 模式另需 `NATIVE_TASK + MM`）。

`NATIVE_TASK=0` 时整个 `kernel/linux/core` 不在 active library 中；最小实现位于
`syscall_host_core.c`：身份/exit/yield/TLS/CPU time/sleep/clone/wait/exec、
信号状态/投递、futex WAIT/WAKE 和 rlimit/umask/prctl/times 策略走 host task
ops；其余进程策略返回 `-ENOSYS`。kt-demo 以
`SYSCALL_LAB_ENABLE_PROC_CREATE=1` 和 `SYSCALL_LAB_ENABLE_EXEC=1` 构建 host
fork/exec 路径；独立 fake host 默认仍为 0。完整 core 保留，供 Stage 8 逐项接回。

## 独立构建与 smoke test

```sh
make lib     # build/libsyscall.a
make test    # build/syscall-smoke（fake host，179 checks）
make audit   # x86_64 + fake host include 的依赖审计
make         # all -> test
```

fake host 提供 `tests/fake_host/include` 的 x86_64 架构头和 host ops；库源文件清单
在 [Makefile](Makefile) 的 `LIB_SOURCES`。构建和测试细节见
[docs/stage5-standalone-build.md](docs/stage5-standalone-build.md)。

```sh
make audit
```

Stage 0（全部模块打开）基线是 53 个 missing include；Stage 7A/7B/7C 当前库审计结果是：

```text
active source files: 26 (excluded by flags/arch: 45)
resolved include paths: 17
host-resolved include paths: 5
missing include paths: 0
headers behind disabled modules: 0
```

这里的 0 是在目标架构 `x86_64` 和 fake host include 条件下的结果；5 个
host-resolved 头为 `types.h`、`arch.h`、`exception.h`、`arch/x86_64/exception.h`、
`asm.h`。不带 host include 的 vendor-only 审计会把这 8 个架构/ABI 头算作缺失。

变化过程：

| 阶段 | missing include | disabled-module deps |
|---|---:|---:|
| Stage 0 | 53 | 0 |
| Stage 1 | 37 | 5 |
| Stage 2 | 29 | 0 |
| Stage 3 | 23 | 0 |
| Stage 4A | 19 | 0 |
| Stage 4B | 11 | 0 |
| Stage 4C | 8 | 0 |
| Stage 5 | 0（host headers） | 0 |
| Stage 6 | 0（host headers；库源未变） | 0 |
| Stage 7A | 0（host headers） | 0（NATIVE_FS 关闭） |
| Stage 7C | 0（host-side lwext4 不进入库） | 0 |
| Stage 7B（核心完成） | 0（host file/fd 能力通过 host ops） | 0 |
| Stage 8A | 0（host brk/mmap/munmap 通过 host ops） | 0 |
| Stage 8B | 0（host sleep 通过 task ops） | 0 |
| Stage 8C | 0（host mprotect/mremap/sbrk 通过 memory ops） | 0 |
| Stage 8D | 0（host fork/wait 通过 task ops） | 0 |
| Stage 8E | 0（host execve 通过 task ops） | 0 |
| Stage 8F | 0（host signals 通过 task ops） | 0 |
| Stage 8G | 0（host CLONE_VM threads 通过 task ops） | 0 |
| Stage 8H | 0（host futex 通过 task ops） | 0 |
| Stage 8I | 0（host task policy 通过 task ops） | 0 |
| Stage 9A | 0（host network port） | 0 |
| Stage 9B | 0（host AF_INET loopback TCP） | 0 |
| Stage 8J | 0（host EINTR 通过 host signal/task 状态） | 0 |
| Stage 9C | 0（host AF_INET UDP datagram） | 0 |
| Stage 9D | 0（host sendmsg/recvmsg + SOL_SOCKET） | 0 |
| Stage 9E | 0（connected UDP + MSG_PEEK） | 0 |
| Stage 8K | 0（host RLIMIT_NOFILE/umask enforcement） | 0 |
| Stage 8L | 0（host SA_RESTART restart info） | 0 |
| Stage 8M | 0（host thread-directed pending_tid） | 0 |
| Stage 9F | 0（host MSG_TRUNC） | 0 |
| Stage 9G | 0（host same-process SCM_RIGHTS） | 0 |
| Stage 9H | 0（host cross-process SCM_RIGHTS） | 0 |
| Stage 8N | 0（host per-task signal mask） | 0 |
| Stage 8O | 0（host file-backed MAP_PRIVATE mmap） | 0 |
| Stage 8P | 0（host ramfs MAP_SHARED writeback） | 0 |
| Stage 8Q | 0（host RLIMIT_AS/DATA enforcement） | 0 |
| Stage 9I | 0（host MSG_WAITALL） | 0 |

Stage 3 新增 `struct syscall_host_memory_ops`，Stage 4A 新增
`struct syscall_host_system_ops`，Stage 4B 新增 `struct syscall_host_task_ops`，
Stage 4C 新增 `struct syscall_host_log_ops`，Stage 7A 新增
`struct syscall_host_file_ops`。memory/system/task/log/file 五类服务均已转到
host ops；active 中不再出现 `driver/time.h`、`task/*`、`time/itimer.h`、
`rt/rt_latency.h`、`platform/platform_ops.h`、`kernel/linux/core/*`、`klog.h`、
`arg.h` 或 `string.h`。原生 core 的完整代码仍保留，由 `NATIVE_TASK` 控制；
`klog.h`/`string.h` 在 native 模式下继续使用原始实现。

## kt-demo 接入

Stage 6 把库接入了真实 x86_64 宿主。kt-demo 在 [`Makefile`](../Makefile) 中直接
编译库的 active 源文件，并新增 [`host/syscall_lab/include`](../host/syscall_lab/include)
作为 `types.h`/`exception.h`/`arch/x86_64/exception.h` 的宿主适配头。其中
`trap_frame_t` 直接复用 kt-demo 的 `struct trap_frame`，SYSCALL 入口不需要重新
打包帧。

宿主实现集中在 [`host/user_mode.c`](../host/user_mode.c)：

- 在 `user_mode_init()` 注册 memory/system/task/log/file 五组 host ops；
- `user_syscall_dispatch()` 改为调用库的 `syscall_handler()`；
- 用户内存拷贝按 per-process root 逐页 `km_pgtable_walk()`，检查 `.user` 和读/写
  权限；坏指针返回 `-EFAULT`，不会触发内核 #PF；
- task ops 使用 kt current task 的 `id`、per-process FS base、`kt_task_exit()` 和
  `kt_sched_yield()`；
- log ops 使用 `console_vprintf()` 和 kt-demo 新增的 `console_write_n()`；
- file ops 位于 [`host/host_fs.c`](../host/host_fs.c)：每个用户进程有 fd 表/cwd，
  文件对象是全局 ramfs node，console fd 0/1/2 和 `/dev/console` 走串口；
  `/ext4/...` 路径由 [`host/ext4_backend.c`](../host/ext4_backend.c) 路由到
  启动时用 lwext4 格式化并挂载到 `/ext4/` 的 8 MiB RAM blockdev；
  host file/fd ops 另外提供 `pipe2`/`poll`/`fcntl`/`getdents64`/`eventfd2`/
  `epoll`/`ioctl`；kt-demo 用
  4 个 256-byte pipe 和 1 ms task sleep 实现阻塞读写与 poll 超时，并为 ramfs
  目录和 lwext4 目录提供 getdents64；
- 库的 `set_current_fs_base` 改为返回错误码，`arch_prctl(ARCH_SET_FS)` 能把
  `-EINVAL` 传回用户。

当前已通过宿主测试的 syscall：`getpid`/`gettid`、`sched_yield`、`exit`/
`exit_group`、`write(fd 1/2)`、`clock_gettime`、`arch_prctl`，以及 Stage 7A 的
`openat`/`read`/`write`/`close`/`fstat`/`lseek`/`newfstatat` 文件闭环和
`-EBADF`/`-EFAULT`/`-ENOSYS` 错误路径；Stage 7B 新增
`readv/writev/pread64/pwrite64/pipe2/poll/fcntl/getdents64/select/pselect6/eventfd2/epoll`
和最小 TTY ioctl（包括 poll/select 超时、pipe HUP、ext4 目录 fd/stat、
epoll level-triggered 和 console termios/winsize）；Stage 8A 另接入
`brk`/`mmap`/`munmap`（匿名内存、堆增长/收缩和 munmap）；Stage 8B 接入
host-backed `nanosleep`/`clock_nanosleep`（相对/绝对 monotonic 和 remaining）；
Stage 8C 接入 `mprotect`/`mremap`（页表属性更新、匿名搬移/扩大/缩小和
`sbrk` host 回调）；Stage 8D 接入 host `fork`/`wait4`（地址空间与 fd 表复制、
子进程恢复、WNOHANG 和子进程回收，仅 fork 语义）；Stage 8E 接入 host
`execve`（只读 `/demo` ELF、argv[0]、地址空间替换、CLOEXEC 关闭和 trap frame
重建）；Stage 8F 接入 host 信号（`rt_sigaction`/`rt_sigprocmask`/
`rt_sigpending`/`rt_sigreturn`/`kill`/`tkill`/`tgkill`，syscall 返回路径投递）；
Stage 8G 增加 host `CLONE_VM|CLONE_THREAD` 线程（共享地址空间/fd/信号状态、
新用户栈和用户 clone trampoline）；Stage 8H 增加 host futex WAIT/WAKE
（进程/地址匹配、waiter 表、kt wait queue 阻塞与 timeout）；Stage 8I 增加
host task policy（rlimit/umask/prctl/times）；Stage 9A 增加 host network port，
当前支持 AF_UNIX SOCK_STREAM socketpair/socket、AF_INET 127.0.0.1 loopback
TCP bind/listen/accept/connect、AF_INET UDP loopback datagram、sendmsg/
recvmsg split iovec、基础 SOL_SOCKET option、connected UDP、MSG_PEEK、读写/
poll/shutdown、fork/dup 引用计数；Stage 8J 接入阻塞 I/O/futex/sleep/wait 的
EINTR；Stage 8K 让 RLIMIT_NOFILE 约束 fd 分配并让 umask 应用到新文件 mode；
Stage 8L 接入 SA_RESTART syscall 重启；Stage 8M 增加 per-signal target TID，
tkill/tgkill 不再被发送线程提前消费；Stage 9F 增加 MSG_TRUNC；Stage 9G 支持
同进程 SCM_RIGHTS fd 传递，Stage 9H 扩展为跨进程 fd 表复制；Stage 8N 增加
per-task signal mask，Stage 8O 增加 MAP_PRIVATE file-backed mmap，Stage 8P
增加 ramfs MAP_SHARED 写回，Stage 8Q 强制执行 RLIMIT_AS/DATA；Stage 9I 支持
stream MSG_WAITALL。kt-demo 的 host 文件对象是 per-process
fd 表 + 全局 ramfs node，另有一条
lwext4 `/ext4/` RAM blockdev 路径；后端支持 console/文件基础操作和 pipe。
SCM_RIGHTS、AF_INET6，
以及 execveat/argv[1..]/envp/auxv、文件映射、SA_RESTART、fcntl 文件锁/目录
dirfd 等增强仍未接入。
细节见 [Stage 9I 进展](docs/stage9i-msg-waitall.md)、
[Stage 8Q 进展](docs/stage8q-rlimit-as-data.md)、
[Stage 8P 进展](docs/stage8p-shared-mmap.md)、
[Stage 8O 进展](docs/stage8o-file-mmap.md)、
[Stage 8N 进展](docs/stage8n-per-thread-mask.md)、
[Stage 9H 进展](docs/stage9h-cross-scm-rights.md)、
[Stage 9G 进展](docs/stage9g-scm-rights.md)、
[Stage 9F 进展](docs/stage9f-msg-trunc.md)、
[Stage 8M 进展](docs/stage8m-thread-signal.md)、
[Stage 8L 进展](docs/stage8l-sa-restart.md)、
[Stage 8K 进展](docs/stage8k-rlimit-umask-enforce.md)、
[Stage 9E 进展](docs/stage9e-connected-udp-peek.md)、
[Stage 9D 进展](docs/stage9d-sendmsg-sockopt.md)、
[Stage 9C 进展](docs/stage9c-host-udp.md)、
[Stage 8J 进展](docs/stage8j-host-eintr.md)、
[Stage 9B 进展](docs/stage9b-host-loopback-tcp.md)、
[Stage 9A 进展](docs/stage9a-host-socket.md)、
[Stage 8I 进展](docs/stage8i-host-task-policy.md)、
[Stage 8H 进展](docs/stage8h-host-futex.md)、
[Stage 8G 进展](docs/stage8g-host-thread.md)、
[Stage 8F 进展](docs/stage8f-host-signal.md)、
[Stage 8E 进展](docs/stage8e-host-exec.md)、
[Stage 8D 进展](docs/stage8d-host-fork.md)、
[Stage 8C 进展](docs/stage8c-mm-protection.md)、
[Stage 8B 进展](docs/stage8b-host-sleep.md)、
[Stage 8A 进展](docs/stage8a-user-memory.md)、
[Stage 7B 进展](docs/stage7b-host-io.md)、
[Stage 7C 报告](docs/stage7c-lwext4.md)、
[Stage 7A 报告](docs/stage7a-host-fs.md) 和
[Stage 6 报告](docs/stage6-kt-demo-host.md)。

## 判断

原模块直接使用 avatar-next 的**具体内核对象**（`task_t`、`mm_struct`、VFS、lwIP、
ext4 类型和全局 current）。Stage 4 已把这些对象从 host-backed active core 中移除，
Stage 5 又完成了 fake host 的独立构建和运行验证，Stage 7A 增加了 host file/fd：

- FS/网络/原生 mm/原生 task core 的交叉引用已经切断，内存、时间、CPU、平台、
  current-task、日志和文件/fd 边界由 memory/system/task/log/file ops 承担；
- active host-backed 代码中不再直接访问 `task_t` 字段，也不再 include `task/*`、
  `klog.h`、`arg.h`、`string.h`；
- 架构/ABI host 头由 `tests/fake_host/include` 提供；x86_64 smoke test 已经走通
  真实 `syscall_handler`、x86 号翻译、用户 pointer EFAULT、host console write、
  host task/log/system/memory/file ops；
- 完整 signal/futex/process 策略仍保留在 `kernel/linux/core`，由 `NATIVE_TASK`
  控制；host task ops 已接回 fork/wait/exec、基本信号投递、CLONE_VM 线程和
  基本 futex、rlimit/umask/prctl/times 基础状态，线程组完整生命周期、完整
  futex 扩展、rlimit 强制执行与完整 signal 语义仍在后续；
- Stage 6 已在 x86 `kt-demo` 上实现并注册四组基础 host ops，Stage 7A 再增加
  file/fd ops；SYSCALL 入口直接调用库的 `syscall_handler()`；demo 原有的
  ring3、用户 root、static PIE、TLS 和多用户进程测试全部保留并通过；
- Stage 7A 在 kt-demo 增加 per-process fd 表/cwd 和全局 ramfs node，注册
  file/fd ops；库侧新增 `syscall_host_fs.c`，`SYSCALL_LAB_ENABLE_FS=1` 默认启用。
  fake host 的 78 项 smoke 和 kt-demo 的文件闭环测试均通过；
- Stage 7B 增加 host pipe/poll/fcntl/getdents64/eventfd2/epoll/ioctl API 和
  `readv/writev/pread64/pwrite64/pipe2/poll/select/pselect6/fcntl/getdents64/eventfd2/epoll`
  与最小 TTY ioctl 实现；fake host 扩展到 166 项检查，kt-demo 验证 pipe、
  poll/select 超时、pread/pwrite、ramfs/ext4 目录 getdents、eventfd、epoll 和
  TTY ioctl；
- Stage 7C 在 kt-demo 的 RAM blockdev 上用 lwext4 创建并挂载 `/ext4/`，host_fs
  将 `/ext4/...` 路由到 lwext4；用户测试覆盖 ext4 文件闭环。库自身仍不包含
  `ext4_*` 依赖；
- Stage 8A 在 kt-demo 注册 host `brk`/`mmap`/`munmap`，增加 heap/mmap VA 布局、
  可回滚页映射和匿名 mmap 测试；
- Stage 8B 增加 host task `sleep_until_ns`，库实现 `nanosleep`/`clock_nanosleep`，
  kt-demo 用 `kt_task_sleep_until_ns` 阻塞；
- Stage 8C 补齐 host `mprotect`/`mremap`/`sbrk`，用户测试覆盖页属性更新和
  匿名搬移/扩大/缩小；
- Stage 8D 增加 host task `clone_current`/`wait_child`，kt-demo 实现 fork、
  子进程地址空间/fd 表复制、wait4/WNOHANG 和回收；
- Stage 8E 增加 host task `exec_current`，kt-demo 在只读 `/demo` 上实现
  execve，替换地址空间、关闭 CLOEXEC fd、重建 argv 栈并改写 trap frame；
- Stage 8F 增加 host signal state/send_signal，库实现 handler 投递、
  sigreturn、阻塞/pending 掩码和 kill/tkill/tgkill，kt-demo 验证 SIGUSR1
  自投递与 unblock 后投递；
- Stage 8G 增加 host CLONE_VM/CLONE_THREAD 线程支持，kt-demo 实现共享 root/
  fd/signal state 的线程、用户栈/trampoline 和线程任务回收；
- Stage 8H 增加 host futex_wait/wake，kt-demo 用 kt wait queue 实现
  FUTEX_WAIT/FUTEX_WAKE、EAGAIN 和 timeout；
- Stage 8I 增加 host task policy，库实现 rlimit/umask/prctl/times，kt-demo
  保存每进程策略并处理 fork/exec/thread 继承/共享；
- Stage 9A 增加 host network port，库新增 socket/socketpair/sendto/recvfrom/
  shutdown 等 hostnet 前端，kt-demo 实现 AF_UNIX socketpair 及 fd/poll 集成；
- Stage 9B 增加 AF_INET 127.0.0.1 loopback TCP，支持 bind/listen/accept/
  connect、getsockname/getpeername 和双向 ring 读写；
- Stage 8J 增加 host blocking EINTR：pipe/socket/eventfd/poll/accept/futex/
  sleep/wait 中断返回 EINTR，futex 等待队列随 signal 唤醒；
- Stage 9C 增加 AF_INET UDP loopback datagram、dgram queue、source sockaddr 和
  poll；
- Stage 9D 增加 sendmsg/recvmsg iovec 聚合/分散和 SOL_SOCKET option；
- Stage 9E 增加 connected UDP 和 MSG_PEEK；
- Stage 8K 增加 RLIMIT_NOFILE fd 分配限制和 umask 文件 mode 应用；
- Stage 8L 增加 SA_RESTART：被信号中断的 syscall 在 handler 返回后重试；
- Stage 8M 增加线程定向 pending_tid，tkill/tgkill 只由目标任务消费；
- Stage 9F 增加 MSG_TRUNC 长度报告；
- Stage 9G 增加同进程 SCM_RIGHTS fd 传递；
- Stage 9H 扩展为跨进程 SCM_RIGHTS fd 复制；
- Stage 8N 增加 per-task signal mask；
- Stage 8O 增加 MAP_PRIVATE file-backed mmap；
- Stage 8P 增加 ramfs MAP_SHARED 写回并修复用户 map 路径 TLB；
- Stage 8Q 强制执行 RLIMIT_AS/DATA；
- Stage 9I 增加 stream MSG_WAITALL；
- 当前 x86 `kt-demo` 仍未启用用户 #PF 按需映射和 COW；AF_INET6
  和真实协议栈/网卡尚未实现；file 侧核心入口已实现
  （pipe/poll/readv/writev/fcntl/getdents64/select/eventfd/epoll/TTY ioctl），
  SA_RESTART、fcntl 文件锁和目录 dirfd 等作为后续增强。Stage 7C 已提供 `/ext4/`
  lwext4 RAM blockdev；还没有真实磁盘驱动；
- kt-demo 的 `host/lib/string.c` 提供库需要的 `memcpy`/`memset`/`strlen`，
  `host/include` 提供 kt 与 trap frame；库契约仍以库内 `syscall_lab_*` 头为准。

下一步继续 Stage 8 的线程组生命周期/COW，以及 Stage 9J 的真实网络评估或
socket option 实际生效。lwext4 host 后端已在 Stage 7C 完成。
