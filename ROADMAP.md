# syscall-lab roadmap

目标：把 avatar-next 的 Linux syscall 模块裁剪成一个可复用库；库负责 ABI、分发和
Linux syscall 语义，宿主通过明确的 port 提供 task/process、用户内存、fd/文件系统、
信号、时间、网络等服务。

当前不是“移植整个 avatar-next”，而是“先分离策略和宿主机制，再按需把子系统接回来”。

## 非目标

- 不在第一阶段复刻完整 VFS、lwIP、ext4 或完整 Linux 进程模型；
- 不把架构机制（SYSCALL/SYSRET、TSS、swapgs、trap frame）放进 Linux 策略库；
- 不保留静默成功桩：未实现、被关闭的 syscall 明确返回 `-ENOSYS`；
- 不删掉原始实现。关闭的入口和代码保留在 `#if` 里，后续按阶段恢复；
- 不把“能编译”当作唯一完成标准；每个阶段都要重新跑依赖审计，知道还缺哪些 host
  服务。

## 当前状态

- **Stage 0 完成**：全部 `kernel/linux/**`、`include/linux/**`、syscall ABI 和 x86
  入口已拷入，基线审计 53 个缺失 include。
- **Stage 1 完成**：`FS/FD/IO` 和 `NET` 入口关闭，原始代码保留；
  审计变为 **37 个缺失 include + 5 个仍被 active 文件引用的已关闭模块头**。
- **Stage 2 完成**：`PROC_CREATE`/`EXEC` 开关关闭进程创建、exec/ELF 加载、exit fd
  清理和文件映射 mmap；原始代码保留。审计变为 **29 个缺失 include + 0 个已关闭
  模块依赖**。
- **Stage 3 完成**：原生 `mm/brk.c`/`mm/mmap.c` 关闭，用户 copy、内存统计、signal
  restorer 页和 brk/mmap 系列进入 `syscall_host_memory_ops`；原始代码保留。审计
  变为 **23 个缺失 include + 0 个已关闭模块依赖**。
- **Stage 4A 完成**：时间、uptime、CPU、syscall latency、平台 reboot/shutdown 进入
  `syscall_host_system_ops`；原始 driver/rt/platform 实现保留。审计变为
  **19 个缺失 include + 0 个已关闭模块依赖**。
- **Stage 4B 完成**：新增最小 `syscall_host_task_ops`，`kernel/linux/core` 在
  `NATIVE_TASK=0` 时整目录退出 active；host-backed core 负责身份/exit/yield/TLS/
  CPU time，完整信号/futex/process 策略保留原实现并推迟到 Stage 8。审计变为
  **11 个缺失 include + 0 个已关闭模块依赖**。
- **Stage 4C 完成**：新增 host log/console ops、库内 `KLOG` 兼容宏、compiler
  va_list 兼容头和 host C runtime 的 string 契约；active 不再 include
  `klog.h`/`arg.h`/`string.h`。审计变为 **8 个缺失 include + 0 个已关闭模块依赖**。
- **Stage 4 完成**：host services 与最小 current-task 边界已经形成；完整
  signal/futex/process 策略仍保留在 `kernel/linux/core`，由 Stage 8 接回。
- **Stage 5 完成**：新增 x86_64 fake host、host arch header 契约、standalone
  Makefile、公开 convenience header 和 60 项 smoke checks。库编译为
  `build/libsyscall.a`；在目标架构 + fake host include 条件下审计为
  **0 个缺失 include + 0 个已关闭模块依赖**。
- **Stage 6 完成**：在 x86 `kt-demo` 上实现真实的 memory/system/task/log host
  ops，SYSCALL 入口改为调用库的 `syscall_handler()`；demo 的 ring3、static PIE、
  TLS 和两用户进程切换回归在 SMP=1/4/8 下通过。新增 `getpid/gettid`、
  `clock_gettime`、坏指针 `EFAULT`、关闭 FS/网络 `ENOSYS` 和多进程身份断言。
- **Stage 7A 完成**：`SYSCALL_LAB_ENABLE_FS` 与 `NATIVE_FS` 拆分；新增 host
  file/fd port 和 host-backed file handler，默认以 console/ramfs 工作；fake host
  扩展到 78 项检查，kt-demo 增加 per-process fd/ramfs 并通过
  `openat/read/write/close/fstat/lseek`。
- **Stage 7C 完成**：kt-demo 引入 first-party lwext4，RAM blockdev 上
  `ext4_mkfs` + `ext4_mount("/ext4/")`，以 host file/fd ops 路由 `/ext4/...`；
  用户测试在 ext4 上验证 `openat/read/write/lseek/fstat/close/newfstatat`。
  库本身仍不依赖 `ext4_*`。
- **Stage 7B 核心完成**：host file/fd port 新增
  `pipe2`/`poll`/`select`/`fcntl`/`getdents64`/`eventfd2`/`epoll`/`ioctl`，
  库实现 `readv/writev/pread64/pwrite64/pipe2/poll(ppoll)/select/pselect6/
  fcntl/getdents64/eventfd2/epoll` 和最小 TTY ioctl；fake host 扩展到 166 项
  检查，kt-demo 用户测试覆盖 pipe、poll/select 超时、pread/pwrite、
  ramfs/ext4 目录 getdents、eventfd、select/pselect、epoll 和 TTY ioctl。
  信号 `EINTR`、fcntl 文件锁、目录 dirfd 等增强留到后续阶段。
- **Stage 8A 完成**：kt-demo 注册 host memory ops 的 `brk`/`mmap`/`munmap`；
  用户进程增加 heap/mmap VA 布局、可回滚的页映射/解除映射，ELF 加载器设置
  heap base；用户测试覆盖匿名 mmap、堆增长/收缩和 munmap。`mprotect`/`mremap`/
  `sbrk`、文件映射、signal/futex/exec 仍待继续 Stage 8（后续 Stage 8C/8D 已补入
  mprotect/mremap 和 host fork/wait）。
- **Stage 8B 完成**：host task port 增加 `sleep_until_ns`；库接回
  `nanosleep`/`clock_nanosleep`（相对/绝对 monotonic、remaining 清零、溢出保护），
  kt-demo 用 `kt_task_sleep_until_ns` 阻塞；fake host 179 项 checks，用户测试
  验证 2ms/1ms 睡眠与 elapsed。
- **Stage 8C 完成**：host memory ops 增加 `mprotect`/`mremap`/`sbrk`；`mprotect`
  使用 `km_pgtable_update_page` + 显式 TLB invalidation；`mremap` 支持原地
  缩小/扩展、MAYMOVE 页复制搬移和 MREMAP_FIXED；用户测试覆盖
  `kt-demo: mprotect/mremap PASS`。fake host 仍 179 项 checks。
- **Stage 8D 完成**：host task port 增加 `clone_current`/`wait_child`；库在
  host 模式启用 `PROC_CREATE` 的 fork 分支和 `wait4` 状态/rusage 编码；
  kt-demo 实现地址空间/fd 表复制、`arch_enter_user_frame` 子进程恢复、
  `WNOHANG` 与子进程回收；用户测试覆盖 fork、getppid、独立内存、继承 pipe、
  child exit 42 和 wait4。fake host 仍 179 项 checks。
- **Stage 8E 完成**：host task port 增加 `exec_current`；库 host 模式启用
  `EXEC` 并实现 `host_execve_handler` 的 path/argv/envp 用户复制；kt-demo 在
  ramfs 中建立只读 `/demo` 用户 ELF，exec 替换当前地址空间、关闭 CLOEXEC fd、
  重建 argv 初始栈、flush TLB 并改写 trap frame；用户测试覆盖 fork+exec、
  missing 路径 ENOENT、只读文件 EACCES、新映像按 argv[0] 分支和退出码 43。
- **Stage 8F 完成**：host task port 增加每进程 `signal_state` 与 `send_signal`；
  库实现 `rt_sigaction`/`rt_sigprocmask`/`rt_sigpending`/`rt_sigreturn`/
  `kill`/`tkill`/`tgkill` 及 syscall 返回路径的信号投递；kt-demo 在用户栈上
  保存 trap frame、调用用户 handler 并经 restorer 返回；用户测试覆盖
  SIGUSR1 自投递、阻塞/pending/unblock 和信号前后状态恢复。
- **Stage 8G 完成**：`clone_current` 增加 child_stack；kt-demo 支持
  `CLONE_VM|CLONE_FS|CLONE_FILES|CLONE_SIGHAND|CLONE_THREAD` 线程，共享
  进程地址空间/fd/signal state，使用新用户栈和用户 clone trampoline；线程
  getpid 返回进程 pid、gettid 返回 task id；测试创建两个线程验证共享全局、
  pid/tid 和宿主 join 回收。
- **Stage 8H 完成**：host task port 增加 `futex_wait`/`futex_wake`；库实现
  FUTEX_WAIT（相对 timeout 转绝对 deadline）和 FUTEX_WAKE，PI 返回 ENOTSUP；
  kt-demo 用 kt wait queue + 8 个 waiter 槽实现按进程/地址匹配的 WAIT/WAKE，
  用户测试覆盖 EAGAIN、无等待者 wake、线程阻塞/唤醒、wake 计数和 2ms
  timeout。
- **Stage 8I 完成**：host task port 增加 `task_policy`；库实现
  `getrlimit`/`setrlimit`/`prlimit64`、`umask`、`prctl` 子集和 `times`；
  kt-demo 增加每进程 rlimit/umask/name/dumpable/no_new_privs 状态并处理 fork
  复制/exec 保留/线程共享；用户测试覆盖 rlimit get/set/prlimit64、umask、
  PR_SET/GET_NAME、dumpable、no_new_privs 和 times。
- **Stage 9A 完成**：新增 host network port（`syscall_host_net_ops`）并打开
  `NET=1`；库新增 socket/socketpair/sendto/recvfrom/shutdown 等 hostnet
  前端；kt-demo 支持 AF_UNIX SOCK_STREAM socketpair/socket、读写/poll/
  shutdown/close 和 fork/dup 引用计数；用户测试验证 socketpair 读写、poll、
  sendto/recvfrom、shutdown EOF。
- **Stage 9B 完成**：kt-demo host socket 增加 AF_INET 地址/端口、listening/
  pending 队列和 127.0.0.1 loopback connect/accept；用户测试验证
  socket/bind(port 0)/listen/getsockname/connect/accept(peer addr)/双向读写/
  getpeername。
- **Stage 8J 完成**：host 阻塞点（pipe/socket/eventfd/poll/epoll/accept/
  futex/sleep/wait）检测 pending signal 返回 EINTR；futex wait queue 在信号
  发送时被唤醒；用户测试覆盖空 pipe read 和 FUTEX_WAIT 被 SIGUSR1 打断，
  handler 运行后原 syscall 返回 -EINTR。
- **Stage 9C 完成**：AF_INET `SOCK_DGRAM` 支持 bind/sendto/recvfrom、自动
  ephemeral 源端口、来源 sockaddr、4 深/256B 数据报队列和 poll；用户测试覆盖
  ping/pong、poll POLLIN 和 client getsockname。
- **Stage 9D 完成**：库实现 sendmsg/recvmsg 的 iovec 聚合/分散（最多 8 个
  iovec、1024B，control 返回 ENOSYS）；host 实现 setsockopt/getsockopt 的
  SOL_SOCKET 基础 option；用户测试在 TCP 连接上验证分裂 iovec 收发、SO_TYPE、
  SO_REUSEADDR 和 SO_RCVBUF。
- **Stage 9E 完成**：UDP connect 保存默认 peer 后 write/read、sendto 无地址使用
  peer、getpeername；host stream/dgram recv 支持 MSG_PEEK（不消费数据）；用户
  测试覆盖 TCP peek 后 recvmsg 和 UDP connect 后 write/read/getpeername。
- **Stage 8K 完成**：RLIMIT_NOFILE 约束 host fd 分配（含 dup3/F_DUPFD），
  umask 应用到 ramfs/ext4 新文件/目录 mode；用户测试验证 NOFILE=4 下第二个
  openat 返回 EMFILE，umask=0077 创建 0666 文件得到 mode 0600。
- **Stage 8L 完成**：signal state 记录用户 syscall 号和指令地址；SA_RESTART
  handler 返回后通过 saved-frame 回到原 syscall 指令重新执行；用户测试验证
  SIGUSR1 打断 pipe read 后 handler 运行、syscall 重启并读到 child 写入的数据。
- **Stage 8M 完成**：signal state 增加 per-signal pending_tid；tkill/tgkill
  按线程/进程目标投递，发送线程不会提前消费；用户测试 worker 线程 tkill
  主线程打断其 pipe read，主线程 handler 运行后返回 EINTR。
- **Stage 9F 完成**：host dgram recv 支持 MSG_TRUNC 返回完整数据报长度、库按
  用户 buffer 截断复制；recvmsg 在截断时设置 msg_flags MSG_TRUNC；用户测试以
  4B buffer 读取 8B UDP 数据报得到返回 8、数据 "1234"。
- **Stage 9G 完成**：host net ops 增加 send_fds/recv_fds；同进程 stream socket
  可通过 SCM_RIGHTS 传递最多 4 个 fd，发送时复制、recvmsg 得到新 fd；用户测试
  通过 socketpair 传递 pipe read 端，关闭原 fd 后新 fd 仍读到数据。
- **Stage 9H 完成**：host fs 支持跨 fd 表复制；SCM_RIGHTS fdmsg 可由接收进程
  在 recvmsg 时复制到自己的 fd 表；用户测试通过 fork child 发送 pipe read fd
  给 parent，parent 关闭原 fd 后仍从新 fd 读到数据。
- **Stage 8N 完成**：task ops 增加 per-task signal mask/saved mask；fork/线程
  继承当前 mask；库 rt_sigprocmask/rt_sigpending/sigreturn/deliver 改用 task mask；
  用户测试 worker 继承阻塞 mask、自行 unblock 后 tkill 自己，主线程 mask 不变。
- **Stage 8O 完成**：host 增加 file pread/size，mmap 支持 MAP_PRIVATE
  file-backed eager 填充；文件与映射页解耦；用户测试映射 `/tmp/mmap_probe`
  并比较文件内容。
- **Stage 8P 完成**：ramfs MAP_SHARED file-backed mmap 在 munmap/进程清理时
  写回 node；新增 file pread 路径，并在用户 map/unmap 后失效 TLB，修复同 VA
  权限变化后的 stale TLB #PF；用户测试写入映射并通过文件读回。
- **Stage 8Q 完成**：host mmap/brk 强制执行 RLIMIT_AS 和 RLIMIT_DATA；用户
  测试设置 AS=0 使 mmap 返回 ENOMEM、设置 DATA=0 使 brk 增长失败并返回旧 brk。
- **Stage 9I 完成**：host stream recv 支持 MSG_WAITALL 循环接收，阻塞直到
  buffer 填满或 EOF/错误；用户测试 worker 分两次写 2+3 字节，主线程
  recvfrom(5, MSG_WAITALL) 得到 5 字节。
- **阶段完成汇总**见 [docs/final-status.md](docs/final-status.md)。
- 下一阶段继续 Stage 8 的线程组/COW 扩展，以及 Stage 9J 真实网络评估。

## 工作原则

1. **入口先关，代码不删**：模块开关见
   `vendor/avatar-next/kernel/linux/syscall_lab_config.h`；case 和 include 用
   `#if SYSCALL_LAB_ENABLE_*` 保留原始内容。
2. **一次只推进一个边界**：每阶段只关一组依赖，更新审计数字，不夹带下一阶段功能。
3. **审计驱动**：`make audit` 必须能说明 active 文件还依赖哪些缺失头和已关闭模块。
4. **最终只留下 port 依赖**：库代码不能直接调用 avatar-next 的全局 current、VFS、
   lwIP、ext4 或具体 `task_t`/`mm_struct`。
5. **错误语义明确**：关闭的 syscall 返回 `ENOSYS`，坏用户指针返回 `EFAULT`，不把
   “没实现”伪装成成功。
6. **架构与策略分离**：`syscall_abi`/trap frame/入口属于 arch host；`kernel/linux`
   的编号、分发和 syscall 语义属于库。

## 阶段

### Stage 0 — 引入与基线盘点（完成）

- 拷入整个 Linux ABI personality，而不是只拷 `syscall.c`；
- 基线审计列出 53 个缺失 include 和全部外部子系统。

### Stage 1 — 文件系统/FD/IO 与网络入口关闭（完成）

- 关闭 `kernel/linux/fs`、`kernel/linux/io`、`kernel/linux/net`；
- 文件描述符/pipe/tty/poll/epoll/eventfd 和 socket 系列 case 全部保留在
  `#if` 中；
- 结果：37 个 missing include + 5 个 disabled module header 仍被 active 文件引用。

验收：日志中可以看出 FS/网络系统调用不会执行原实现；审计确认 residual 来自
`core/proc_lifecycle.c`、`exec/` 和 `mm/mmap.c`。

### Stage 2 — 进程生命周期 / exec / fd 清理边界（完成）

目标：去掉 active 文件对已关闭 FS/网络模块的残留引用。

实际改动：

- 新增 `SYSCALL_LAB_ENABLE_PROC_CREATE`（clone/fork/vfork）和
  `SYSCALL_LAB_ENABLE_EXEC`（execve/execveat + `kernel/linux/exec`）；
- `core/proc_lifecycle.c`：fd 清理在 `sys_exit()` 中按 FS 关闭；exec 辅助函数和
  handler 按 EXEC 关闭；`clone_handler()` 按 PROC_CREATE 关闭；相关 include 也按
  开关包住；
- `exec/` 和 `include/linux/exec.h` 在 EXEC 关闭时退出 active source set；
- `mm/mmap.c`：文件映射分支按 FS 关闭，FS 关闭时非匿名 `mmap` 返回 `-ENOSYS`；
  fd/VFS/设备映射 include 也随 FS 关闭；
- `syscall.c`：clone/execve/execveat 自定义入口和 Linux 入口按开关保留；
- 原代码全部留在 `#if` 中。

结果：

```text
active source files: 25 (disabled by flags: 33)
missing include paths: 29
headers behind disabled modules: 0
```

验收达成：`headers behind disabled modules` 为 0；ext4、`fs/vfs`、fd/pipe/pty/ksocket
不再从 active 文件出现。剩余 29 个缺口都属于 task/process、mm、time/driver/platform
和基础运行库等 host 类依赖。`Unknown syscall` 日志到显式 disabled 表项的统一仍留到
后续 syscall core 阶段。

### Stage 3 — 内存与用户指针边界（完成）

目标：把 syscall 语义和具体 mm 实现分开。

实际改动：

- 新增 `include/syscall_host.h` 和 `kernel/linux/syscall_host_memory.c`，定义
  `struct syscall_host_memory_ops`：
  - user copy / user range；
  - total/free pages、page size；
  - user signal-return page；
  - brk/sbrk/mmap/munmap/mprotect/mremap；
- `SYSCALL_LAB_ENABLE_MM=0` 时，原生 `mm/brk.c`/`mm/mmap.c` 退出 active source set，
  同名函数改由 host-backed wrapper 提供；`fs/path` 的 copy 函数也按 FS 开关由 host
  copy wrapper 替代；
- `syscall.c`：mm include 按 MM 开关保留；`sysinfo` 在 host 模式使用 memory ops 的
  内存统计和 page size；`madvise` 在 MM 关闭时明确返回 `-ENOSYS`；
  UART `signal_check_uart()` polling 按 FS 关闭；strace 日志中的 mm heap 字段按
  MM 关闭；
- `core/signal.c`：x86 signal restorer 页在 host 模式来自 memory ops；
- `core/proc_lifecycle.c`：clone/exec 使用的 mm include 按
  `PROC_CREATE || EXEC` 保留；
- `mm/pmap_compat.c`：`arch_prctl(ARCH_GET_FS)` 改为 safe user copy；
- 原生 mm 文件完整保留，`SYSCALL_LAB_ENABLE_MM=1` 可恢复；配置头会检查
  `FS -> MM`、`PROC_CREATE/EXEC -> MM` 等依赖。

结果：

```text
active source files: 25 (disabled by flags: 35)
missing include paths: 23
headers behind disabled modules: 0
```

验收达成：active 中不再出现 `mm/` include；剩余 23 个缺口只属于架构/ABI、
task/process/RT、driver/platform/time 和基础运行库。用户内存访问、brk/mmap 系列和
signal restorer 页已经由 host port 承担。原生 host 未注册 memory ops 时，copy 返回
EFAULT，地址空间操作返回 ENOSYS，sigret 页为 0。

### Stage 4 — host services 与 current-task 边界（完成）

#### Stage 4A — 时间、CPU、平台、RT（完成）

- 新增 `struct syscall_host_system_ops` 和
  `kernel/linux/syscall_host_system.c`：
  - `monotonic_ns` / `uptime_ms` / `delay_ms`；
  - `current_cpu` / `cpu_count`；
  - `syscall_latency`；
  - `reboot` / `shutdown`；
- `syscall_internal.h` 的 `kernel_get_ns()` 改走 host；
- `syscall.c` 删除 task/cpu、rt_latency、platform include，改用 host system ops；
- `syscall_trace.c` 删除 driver/time、task/cpu，CPU 环上限改为
  `SYSCALL_LAB_MAX_CPUS`（默认 16，可覆盖）；
- futex/resource/sched 的 `timer_get_ns()` 改走 `kernel_get_ns()`；
- `reboot`/`shutdown` 走 host；不再直接调用 platform ops。

结果：19 个 missing include，0 个 disabled-module deps；active 中剩余的
`driver/time.h`、`task/cpu.h`、`rt/rt_latency.h`、`platform/platform_ops.h` 已清零。

#### Stage 4B — 最小 current-task host port（完成）

这一阶段的目标是给 host-backed core 一个不依赖具体 `task_t` 的 current-task 视图，
不是把完整 Linux signal/futex/process 策略移植到宿主：

- 新增最小 `syscall_host_task_ops`：pid/tid/ppid、uid/gid、user 标记、
  process_count、TLS base、CPU time、exit、yield；
- 新增 `SYSCALL_LAB_ENABLE_NATIVE_TASK`，默认 0：
  - 0 时 `kernel/linux/core` 整目录不进入 active library；
  - 1 时恢复原始 task/signal/futex/process 实现；
  - `MM/FS` 以及 `PROC_CREATE/EXEC` 显式依赖 native task；
- 新增 `kernel/linux/syscall_host_task.c` 和
  `kernel/linux/syscall_host_core.c`；
- host-backed core 的身份、exit/yield、TLS、getrusage 和 sysinfo.procs 走 host
  task ops；信号、futex、wait、nanosleep、rlimit、groups、umask、prctl 等返回
  `-ENOSYS`；
- `syscall.c` 中 task_t 字段访问全部加进 NATIVE_TASK 分支，host 模式不再 include
  `task/*`、`time/itimer.h`、`linux/core/futex.h`；
- 原始 `kernel/linux/core`、itimer 和 affinity 实现仍完整保留。

结果：active 20 个文件，11 个 missing include（8 架构/ABI + 3 运行库），
0 disabled-module deps；active host 代码不再 include `task/*` 或 `time/itimer.h`。

注意：当前 `make audit` 只做 include 级审计，**不等价于符号级链接检查**。本阶段
另外用 avatar-next 通用头和 `gcc -c`/`ld -r` 做了 host 模式的语法与未解析符号检查；
剩余未解析项只有 logging/格式化符号（`klog_*`、`my_vsnprintf` 等）。Stage 5 的
fake host 构建会替代这一类临时检查。

#### Stage 4C — 运行库/日志边界（完成）

- `include/syscall_lab_arg.h`：compiler `va_list` 兼容层；
- `include/syscall_lab_string.h`：host C runtime 契约（`memcpy`/`memset`/
  `strlen`），kt-demo 的 `host/lib/string.c` 已经提供实现；
- `struct syscall_host_log_ops` + `kernel/linux/syscall_host_log.c`：
  - `vprintf` 格式化日志；
  - 可选 `vformat` 供 syscall trace renderer 使用；
  - `write` 原始控制台输出，供私有 `SYS_WRITE` 使用；
- `include/syscall_lab_log.h`：库内 `KLOG_*` 兼容宏，默认日志级别 info，
  可通过 `SYSCALL_LAB_LOG_LEVEL` 覆盖；
- active `syscall.c`/`syscall_trace.c` 不再 include `klog.h`/`arg.h`/`string.h`；
- native task 模式保留 `klog.h`/`string.h` 原始头，host-backed 模式使用库内契约。

结果：24 个 active 文件，8 个 missing include（全部是架构/ABI host 头），
0 disabled-module deps。current-task/signal/futex/process 完整策略仍按 Stage 8
处理；Stage 5 可以直接进入 standalone build 和 fake host smoke test。

### Stage 5 — Syscall Core 库（完成）

目标：产出可独立链接的最小库。

已完成：

- `include/syscall_lab.h` 公共 convenience header；
- **保留大 switch 分发**（本阶段决策），不引入表驱动；
- x86 syscall 号翻译仍在 `syscall.c` 的 `#if ARCH_X86_64` 块内，未单独拆成
  arch adapter 文件；这是后续架构清理，不影响已验收的 host-backed 库；
- `SYSCALL_LAB_ENABLE_AVATAR_ABI` 默认 0，私有 `SYS_*` 号段不再进入 switch；
- `TASK_INFRA_TEST` 仍保留在 `NATIVE_TASK` 分支，不进入 host 库；
- active 源文件源清单由 [Makefile](Makefile) 的 `LIB_SOURCES` 固定；
- 新增 x86_64 fake host：
  - `tests/fake_host/include`：types/arch/trap-frame/asm 头契约；
  - `tests/fake_host/fake_host.c`：memory/system/task/log host ops；
  - `tests/fake_host/platform.c`：libc、格式化、setjmp/longjmp exit 捕获；
- Linux `write` 在 FS 关闭时提供 fd 1/2 的 host console 路径；
- TLS MSR 写入归 host task ops，库内 `arch_prctl` 不再执行 `wrmsr`；
- `make lib`、`make test`、`make audit` 和默认 `make` 可用。

验收：`build/libsyscall.a` 可构建；fake host 通过 60 项 smoke check，覆盖
identity、yield、Linux console write、clock/time、sysinfo/getcpu、getrusage、
uname、arch_prctl、ENOSYS、EFAULT、log/vformat、exit/exit_group；未启用 syscall
返回 `-ENOSYS`。目标架构的 host include 下审计 missing 0。

已知后续清理项：x86 translation 文件拆分、`TASK_INFRA_TEST` 彻底移除、公共 header
不再间接包含 `syscall_internal.h`；这些都不阻塞 Stage 6。

### Stage 6 — kt-demo 首个宿主（完成）

目标：让库在现有 x86 `kt-demo` 上跑起来，FS/网络仍然关闭。

实际改动：

- kt-demo 的 `Makefile` 编译库的 active 源文件，并增加：
  - `host/syscall_lab/include` 基础类型/trap-frame 架构适配头；
  - 库的 vendor include/kernel 路径；
  - 与 `SMP` 一致的 `SYSCALL_LAB_MAX_CPUS`；
- `host/syscall_lab/include/arch/x86_64/exception.h` 直接复用 kt-demo
  `host/include/trap.h` 的 `struct trap_frame` 并 typedef 为 `trap_frame_t`，
  不复制帧布局；
- `host/user_mode.c` 的 `user_syscall_dispatch()` 改为调用
  `syscall_handler(frame)`，旧的临时 switch 删除；
- 在 `user_mode_init()` 注册四组 host ops：
  - memory：按 per-process root 逐页 walk，检查 `.attrs.user` 和读/写权限，
    支持跨页 copy、字符串 copy、range 检查；
  - system：时间、uptime、busy delay、当前 CPU、CPU 数；
  - task：kt current task id/身份、进程数、FS base + MSR、exit、yield；
  - log：`console_vprintf()` 和新增的 length-bounded `console_write_n()`；
- `syscall_host_task_ops.set_current_fs_base` 改为返回 `error`，使
  `arch_prctl(ARCH_SET_FS)` 能把非法地址的 `-EINVAL` 传回用户；
- kt-demo 用户 C 程序增加 `-mno-sse/-mno-mmx/-mno-80387`（用户态没有 FPU/SIMD
  上下文；新增测试中的结构体初始化曾生成 SSE 指令并触发 ring3 `#UD`）；
- 用户测试补充：`getpid/gettid`、`clock_gettime`、坏 fd、坏指针（内核低地址
  映射）、未知 syscall、关闭的 `read`/`socket`、正常 console write 返回值；
- 裸汇编用户测试的退出路径使用 `exit_group(231)`，C 用户测试继续使用
  `exit(60)`。

验收结果：

- `make SMP=1/4/8` + `make run SMP=...` 均通过；
- ring3/static PIE/TLS/两用户进程切换仍通过（`yields=8` 固定）；
- `getpid/gettid`、`clock_gettime`、`EFAULT`、`ENOSYS` 断言通过；
- 库独立构建的 60 项 fake host smoke check 仍通过；依赖审计仍为 0 missing
  （host headers 条件下）。

已知边界：FS/VFS/fd、网络、signal/futex/process、brk/mmap、用户 #PF fixup 仍未
启用；`sysinfo` 的 total/free page、`getrusage` CPU time、syscall latency、
reboot/shutdown 和 trace `vformat` 尚未由 kt-demo 注册。用户任务仍 pin 在 CPU0。

### Stage 7 — Host FS/FD/IO（核心完成）

目标：文件 syscall 通过 host fd/文件接口工作，库本身不依赖 `ext4_*`。

#### Stage 7A — host file/fd frontend + console/ramfs（完成）

- 新增 `struct syscall_host_file_ops`、`struct syscall_host_stat`、canonical
  open/*at/seek flags 和 `syscall_lab_set_file_ops()`；
- `SYSCALL_LAB_ENABLE_FS=1` 表示 file syscall 前端；原 avatar-next fs/io 实现
  保留在 `SYSCALL_LAB_ENABLE_NATIVE_FS`（当前 0，未接回 Makefile）；
- `syscall_host_memory.c` 的 copy wrapper 改为按 `!NATIVE_FS` 提供；
- 新增 `syscall_host_fs.c`，实现 `openat/read/write/close/lseek/fstat/
  newfstatat/getcwd/chdir/faccessat/unlinkat/renameat/dup/dup3/mkdirat/
  ftruncate/fsync/fdatasync` 的 host 调用封装；未接回的入口明确 `-ENOSYS`；
- fake host 增加 console/ramfs 文件后端和文件 syscall 测试，smoke test 由
  60 项扩展到 78 项；
- kt-demo 为每个 `user_mode_process` 增加 `struct host_fs`（fd 表 + cwd），实现
  console/ramfs host 后端并注册 file ops；用户测试覆盖
  `openat -> write -> lseek -> read -> fstat -> close -> newfstatat`、坏 path
  pointer `-EFAULT`、不存在路径 `-ENOENT`、关闭后 `-EBADF`；
- 依赖审计：active 26 文件，17 个 resolved include，5 个 host header，missing 0，
  disabled-module deps 0。

验收：库独立构建/78 项 smoke 通过；kt-demo 的 ring3/static PIE/用户进程切换
仍通过，且文件闭环测试通过。

#### Stage 7B — pipe / tty / poll / epoll（核心完成）

已完成（本轮）：
- host API 增加 `struct syscall_host_pollfd`、`POLL*` 事件位和
  `pipe2`/`poll` ops；
- 库实现 `readv/writev`、`pread64/pwrite64`、`pipe2`、`poll/ppoll`；
  `pread/pwrite` 通过 `lseek -> read/write -> restore` 模拟；
- kt-demo 增加 4 个 256-byte pipe、fd 引用计数、阻塞读写的 task sleep、
  poll 就绪/超时、dup/dup3 pipe 引用计数；
- host API 增加 `struct syscall_host_dirent64`、`F_*` 常量和
  `fcntl`/`getdents64` ops；
- 库实现 `fcntl` 和 `getdents64`；fd/目录池由宿主管理；
- kt-demo 实现 `F_GETFD/F_SETFD/F_GETFL/F_SETFL/F_DUPFD*`，ramfs 目录遍历，
  以及 lwext4 目录 handle pool（open/dup/close/fstat/getdents/pending）；
  ext4 目录 fd 使用独立 fd kind，目录项按 Linux dirent64 输出；
- 库实现 `select`/`pselect6`：解析 fd_set，调用 host poll，映射回三个集合；
- host API 增加 `eventfd2`，kt-demo 增加 eventfd pool、EFD_SEMAPHORE、
  8-byte read/write、POLLIN/POLLOUT 和 refcount；fake host 增加 eventfd 和
  select 测试；
- host API 增加 epoll 常量/事件结构和
  `epoll_create1/epoll_ctl/epoll_pwait`，kt-demo 实现 4 个 epoll 实例、每实例
  64 项、level-triggered 就绪和 fd 关闭清理；
- 库实现 epoll 三个入口，按 x86_64 packed/AArch64 16-byte 布局复制
  `epoll_event`；host API 增加 `ioctl`，库实现 `TCGETS/TCSETS*/TIOCGWINSZ/
  TIOCSWINSZ/FIONBIO`，kt-demo 提供 console termios/winsize；
- fake host 增加 pipe/poll/fcntl/getdents/eventfd/epoll/ioctl 测试，smoke
  checks 当时为 **166**（Stage 8B 后当前为 179）；kt-demo 用户测试覆盖 epoll create/ADD(重复)/等待/MOD/
  DEL、TTY TCGETS/TCSETS/TIOCGWINSZ、未知 ioctl `-ENOTTY`、坏指针 `-EFAULT`
  和 FIONBIO。SMP=1/4/8 通过。

后续增强（Stage 8/后续）：
- poll/select/epoll 的信号唤醒/`-EINTR`；
- `fcntl` 文件锁命令（F_GETLK/F_SETLK/F_SETLKW）；
- ext4 目录 fd 作为 *at dirfd、目录 lseek/rewind；
- epoll 嵌套、EPOLLET/EPOLLRDHUP 和按 open-file-description 的关闭语义；
- TTY 输入/FIONREAD/TIOCGPGRP 等扩展；
- 更多 fd/pipe 容量（当前 poll 最多 128 fd、select 一次最多 128 个被选中 fd、
  readv/writev 最多 1024 iovec、4 个 pipe/256 字节、4 个 eventfd、4 个 epoll）。

#### Stage 7C — lwext4 host 后端（完成）

- vendored avatar-next `fs/ext4/lwext4` 源码（含 LICENSE/rbtree.h 和适配后的
  `CONFIG_JOURNALING_ENABLE=0` 配置）；
- kt-demo 提供 freestanding libc shim、1 MiB 静态堆、`qsort`/string 兼容函数、
  8 MiB RAM blockdev 和 `host/ext4_backend.c`；
- 启动时 `ext4_mkfs` 创建文件系统并挂载到 `/ext4/`（RAM blockdev，非持久磁盘，
  无 journal）；
- host_fs 用全局 refcounted lwext4 open-file pool，per-process fd 表保存
  handle；`/ext4/...` 走 lwext4，其余路径仍走 ramfs/console；
- 用户测试覆盖 `/ext4/lwext4_test` 的
  `openat/read/write/lseek/fstat/close/newfstatat`；SMP=1/4/8 通过；
- 库审计不变（`syscall-lab` 源码不包含 lwext4）。

已知边界：lwext4 使用全局缓存且未加 SMP 锁；RAM 盘每次启动重新格式化。
Stage 7C 时尚未支持目录 fd/getdents64、readv/writev、pipe/poll 和 fcntl；
Stage 7B 后续已补入这些入口，最新状态见 Stage 7B 段。

### Stage 8 — Host task/mm/signal/futex 与进程/exec（进行中）

#### Stage 8A — 用户 brk / mmap / munmap（完成）

- kt-demo 注册 `struct syscall_host_memory_ops` 的 `brk`、`mmap`、`munmap`；
- 每个用户进程增加 heap base/end；ELF 加载器取最高 PT_LOAD 页末尾为 heap base，
  heap 与 mmap 区、栈区不重叠；
- 新增可失败的页分配、页表映射和解除映射 helper，失败时回滚；
- 支持匿名 mmap（private/shared、MAP_FIXED），按保护位映射读/写；当前未启用
  NX，所有用户页仍可执行；
- `brk` 支持查询、按页增长和收缩；`munmap` 释放 mmap 区 owned page；
- 用户测试：`kt-demo: brk/mmap/munmap PASS`，SMP=1/4/8 通过；
- fake host 当时以 166 项库 smoke checks 通过；库源码不依赖具体 `mm_struct`。

#### Stage 8B — host nanosleep / clock_nanosleep（完成）

- `struct syscall_host_task_ops` 增加 `sleep_until_ns` 和
  `syscall_lab_sleep_until_ns()`；
- 库 host core 实现 `nanosleep`/`clock_nanosleep`：相对时间、TIMER_ABSTIME、
  remaining 清零和溢出保护；Stage 8B 时未接信号，Stage 8J 已补 EINTR；
- kt-demo 使用 `kt_task_sleep_until_ns()`，睡眠期间恢复 syscall 入口的关中断
  状态；
- fake host 增加确定性 sleep hook，smoke checks 当前为 **179**；用户测试验证
  2 ms nanosleep、1 ms 相对/绝对 clock_nanosleep 和 elapsed；
- CLOCK_REALTIME 的绝对时间暂按 monotonic deadline 解释。

#### Stage 8C — host mprotect / mremap / sbrk（完成）

- `mprotect` 逐页更新用户页表 R/W 属性，并在 break-before-make 前后显式
  `arch_tlb_invlpg()`；当前 NX 未启用，execute 仍为真；
- `mremap` 支持匿名映射的原地缩小、紧邻空闲时的原地扩展、MAYMOVE 复制搬移和
  MREMAP_FIXED；搬移按旧页属性复制，扩展页清零，完成后释放旧页；
- `sbrk` 包装 host `brk`，当前 Linux 用户路径仍走 `brk`；
- 用户测试覆盖 mprotect 读回、mremap 搬移/扩大/缩小、数据保留、munmap 和
  非页对齐 EINVAL；SMP=1/4/8 通过；fake host 仍 179 项 checks。

#### Stage 8D — host fork 与 wait/进程继承（完成）

- host task port 增加 `clone_current` 与 `wait_child`；`PROC_CREATE` host 模式
  不再要求 native task/mm；
- 库 host core 实现 `host_clone_handler` 和 `wait_handler`：fork 返回子 PID，
  wait4 编码 `exit_code << 8` 并写 18 项 rusage；waitid 仍 ENOSYS；
- kt-demo 复制地址空间（逐页复制、无 COW）、fd 表/cwd（pipe/eventfd/ext4
  handle 引用计数）、trap frame（子进程 rax=0）；子进程通过新 task 和
  `arch_enter_user_frame()` 恢复；
- 支持阻塞 wait 和 `WNOHANG`（新 kt handle 查询 API）；join 后回收子进程
  VM/fd 表；
- 用户测试覆盖 fork、getppid、WNOHANG、子进程独立内存、pipe fd 继承、child
  exit 42、wait4 status；输出 `kt-demo: fork/wait4 PASS`；
- 仅 fork 语义；不支持 CLONE_VM 线程、exec、多子进程、exit-signal/wait 状态、
  open-file-description 共享 offset 和 epoll fd fork。

#### Stage 8E — host execve 与进程映像替换（完成）

- host task port 增加 `exec_current`；`EXEC` host 模式不再要求 native task/mm；
  库 host 模式实现 `host_execve_handler`，复制 path、argv 和 envp 内核副本；
  `execveat` 暂返回 ENOSYS；
- kt-demo 将嵌入 user ELF 复制到 ramfs 只读 `/demo`（文件上限提升到 32 KiB）；
  `host_fs_load_executable` 只接受只读 ramfs 文件，read-only 节点拒绝写打开、
  write 和 ftruncate；`host_fs_close_cloexec` 在 exec 时关闭 O_CLOEXEC fd；
- `host_exec_current` 解除旧用户映射、重载 ELF、重建仅含 argv[0] 的初始栈、
  重置 fs_base，关闭 CLOEXEC fd，flush 当前 root 的 TLB，并改写 trap frame
  到新入口/新栈；
- 用户测试覆盖 `/missing` ENOENT、`/demo` O_RDWR EACCES、fork 子进程
  `execve("/demo", ["exec-child"])`、新映像检查 fd 3（CLOEXEC）已关闭并
  exit(43)；父进程 wait4 验证 status=(43<<8)；
- 关键输出 `kt-demo: exec image running` / `kt-demo: execve PASS`；SMP=1/4/8
  通过；fake host 仍 179 项 checks。

#### Stage 8F — host 信号投递与 rt_sigreturn（完成）

- host task port 增加每进程 `signal_state` 和 `send_signal`；
- 库实现 `rt_sigaction`（32 字节内核 ABI）、`rt_sigprocmask`、`rt_sigpending`、
  `rt_sigreturn`、`kill`/`tkill`/`tgkill`；host core 在 syscall 返回路径投递
  pending 信号，支持 SIG_IGN/SIG_DFL 和用户 handler；
- x86_64 投递在用户栈保存 trap frame 与 restorer 返回地址，屏蔽当前信号和
  sa_mask；`rt_sigreturn` 恢复 frame/blocked；栈写失败会回滚 pending/blocked；
- kt-demo 为每个用户进程保存 signal state，fork 复制 actions/blocked 并清除
  pending，exec 重置 actions；`send_signal` 支持 kill pid 语义及 tkill/tgkill
  的单线程查找；
- 用户测试安装 SIGUSR1 handler 和用户 restorer，验证 kill 自投递、handler
  执行、sigreturn 恢复、信号阻塞时 pending 保留以及 unblock 后投递；
- 关键输出 `kt-demo: signal PASS`；SMP=1/4/8 通过；fake host 仍 179 项 checks。

#### Stage 8G — CLONE_VM 线程与共享地址空间（完成）

- `clone_current(flags, child_stack, frame)` 增加子栈参数；库把 clone 的
  `regs[1]` 传给宿主；
- host clone 接受 `CLONE_VM|CLONE_FS|CLONE_FILES|CLONE_SIGHAND|CLONE_THREAD`，
  线程必须提供非零用户栈；其他 flags 返回 ENOSYS；
- kt-demo 分配独立 thread ext（最多 4 个），线程共享 process/root/maps/fs/
  signals/heap；start_frame 复制调用者 trap frame，设置 rax=0、rsp=child_stack；
- 线程任务入口 `user_thread_entry()` 恢复保存的 trap frame；`getpid()` 返回
  进程 pid（主线程 pid），`gettid()` 返回 kt task id；
- 用户 `demo_user.c` 提供内嵌 x86_64 clone trampoline：父进程返回 tid，子进程
  切换到新栈调用 worker，worker 返回后 exit(60)；
- 测试创建两个线程，worker 检查 getpid/gettid、写共享 `thread_done[]`，主线程
  yield 等待完成；主任务结束后测试宿主 join 线程任务并释放槽位；
- 关键输出 `kt-demo: clone thread PASS`；SMP=1/4/8 通过；fake host 仍 179 项
  checks。

#### Stage 8H — host futex WAIT / WAKE（完成）

- host task port 增加 `futex_wait(uaddr, expected, deadline_ns)` 和
  `futex_wake(uaddr, count)`；
- 库 `futex_handler` 解析 FUTEX_WAIT/FUTEX_WAKE、屏蔽 PRIVATE/CLOCK_REALTIME、
  复制并转换相对 timeout，PI 操作返回 ENOTSUP，其他 op 返回 ENOSYS；
- kt-demo 增加全局 `kt_wait_queue_t` 和 8 个 waiter；等待条件在 wait queue
  锁下复核用户 32-bit word，waker 按 process pointer + uaddr 匹配并
  `signal_all`，返回实际唤醒数量；timeout 使用 kt 1 ms tick；
- 用户测试覆盖 EAGAIN、无 waiter wake 返回 0、跨线程 FUTEX_WAIT/FUTEX_WAKE、
  wake 计数 1、worker 检查共享 word 和 2ms timeout 返回 ETIMEDOUT；
- 关键输出 `kt-demo: futex wait/wake PASS`；SMP=1/4/8 通过；fake host 仍
  179 项 checks。

#### Stage 8I — host rlimit / umask / prctl / times（完成）

- host task port 增加 `task_policy` 状态指针；kt-demo 在每进程保存 16 项
  rlimit、umask、任务名、dumpable、no_new_privs、pdeathsig 和 start_time_ns；
- 库 host core 实现 get/set/prlimit64（NOFILE 硬上限、cur<=max、非 root 限制、
  old_limit 返回修改前值）、umask、PR_SET/GET_NAME、PR_SET/GET_DUMPABLE、
  PR_SET/GET_NO_NEW_PRIVS、PDEATHSIG 和 times（100 Hz tick）；
- fork 复制策略并重置 start time；exec 保留；线程共享；prlimit64 仅支持当前
  进程；
- 用户测试覆盖 rlimit 默认/修改/读取、prlimit64 旧值、umask 交换、任务名、
  dumpable、no_new_privs 和 times 返回值；输出
  `kt-demo: rlimit/umask/prctl/times PASS`；
- 关键输出 SMP=1/4/8 通过；fake host 仍 179 项 checks。

#### Stage 8J — blocking I/O / futex / signal EINTR（完成）

- 新增 host `user_signal_pending_interrupt()`，按 pending&~blocked 和
  SIG_IGN/default-ignore 集合判定是否中断；
- host_fs 的 pipe/socket/eventfd 阻塞循环、poll/select、epoll_pwait、AF_INET
  accept 返回 `-EINTR`；host sleep 改成 1ms chunk 检查；wait_child 每 1ms
  检查 child exit/signal；
- futex waiter 增加 interrupted 状态；host_send_signal 设置 pending 后
  `kt_wait_queue_signal_all()` 唤醒等待者；FUTEX_WAIT 被信号打断返回 EINTR；
- 用户测试用 fork child 发送 SIGUSR1：
  - 父进程空 pipe read 返回 `-EINTR`，SIGUSR1 handler 设置 marker；
  - 父进程 FUTEX_WAIT 返回 `-EINTR`，handler 设置 marker；
  - 两次 wait4 正常回收 child；
- 关键输出 `kt-demo: blocking read EINTR PASS` 与
  `kt-demo: futex EINTR PASS`；SMP=1/4/8 通过；fake host 仍 179 项 checks。

#### Stage 8K — RLIMIT_NOFILE 与 umask 强制执行（完成）

- host 增加 `user_current_nofile_limit()`/`user_current_umask()`；
- fd 分配器、F_DUPFD 和 dup3 受 RLIMIT_NOFILE 限制；所有 fd 路径（openat/
  socket/pipe/eventfd/epoll）统一生效；
- openat/mkdirat 对 ramfs 和 ext4 新对象应用 `mode & ~umask`；
- 用户测试验证 NOFILE=4 下 openat 第二个 fd 返回 EMFILE，umask=0077 创建
  0666 文件 fstat mode=0600；关键输出
  `kt-demo: rlimit/umask enforcement PASS`；
- fake host 仍 179 项 checks；SMP=1/4/8 通过。

#### Stage 8L — SA_RESTART 系统调用重启（完成）

- signal state 增加 restart syscall nr/rip 字段；syscall.c 在翻译前记录用户
  ABI 号和 `rip-2`；
- deliver_pending_signals 在 action 带 SA_RESTART 且返回 -EINTR 时修改 saved
  frame 的 rip/rax，用户 handler 后 rt_sigreturn 回到原 syscall 指令重试；
- 用户测试安装带 SA_RESTART 的 SIGUSR1 handler，child 发信号后写 pipe，
  parent read 经 handler 后重启并返回 1；输出 `kt-demo: SA_RESTART PASS`；
- fake host 仍 179 项 checks；SMP=1/4/8 通过。

#### Stage 8M — 线程定向 pending signal（完成）

- signal state 增加 `pending_tid[NSIG]`；host 新增 `user_find_by_tid()`，
  支持主线程 pid 和 thread slot task id；
- tkill/tgkill 设置 per-signal target；kill 进程定向清 target；fork/exec
  重置 target；
- host interrupt 判定和库 deliver_pending_signals 都按当前 task id 过滤；
- 用户测试 worker 线程 tkill(main_tid,SIGUSR1) 打断主线程空 pipe read；
  worker 的 syscall 返回不消费信号；输出
  `kt-demo: thread-directed signal PASS`；
- fake host 仍 179 项 checks；SMP=1/4/8 通过。

#### Stage 8N — per-thread signal mask（完成）

- task ops 增加 signal_mask_get/set 和 saved_mask_get/set；
- user_mode_ext 保存 per-task blocked/saved mask；fork/CLONE_VM 线程继承当前
  mask；host pending-interrupt 使用当前 task mask；
- 库 sigprocmask/sigpending/sigreturn/deliver 改用 task mask；sigpending 按
  pending target 过滤；deliver 保存/恢复 task saved mask；
- 用户测试主线程 block SIGUSR1，worker 继承、自行 unblock 并 tkill 自己，
  worker handler 运行且主线程 mask 保持 blocked；输出
  `kt-demo: per-thread signal mask PASS`；
- fake host 仍 179 项 checks；SMP=1/4/8 通过。

#### Stage 8O — file-backed mmap（完成）

- host 增加 `host_fs_pread()`/`host_fs_file_size()`，支持 ramfs node 和 ext4
  handle 的 offset 读取；
- `user_host_mmap()` 支持 MAP_PRIVATE file-backed：offset 页对齐、按文件
  大小 eager 填充，EOF 后页保持零；MAP_SHARED 返回 ENOSYS；
- `HOST_FS_FILE_MAX` 提升到 48 KiB，确保增长后的 embedded `/demo` ELF
  完整复制并保持 read_only；
- 用户测试创建 `/tmp/mmap_probe`，写入内容后以 O_RDONLY mmap 并逐字节比较；
- 输出 `kt-demo: file-backed mmap PASS`；fake host 仍 179 项；SMP=1/4/8
  通过。

#### Stage 8P — MAP_SHARED 写回（完成）

- host 增加 `host_fs_mmap_node()`/`host_fs_mmap_writeback()`；ramfs node 可
  在 mmap 时返回 node index/size/writable，unmap 时写回 EOF 内内容；
- user_map_entry 增加 shared/file_node/file_offset 跟踪；munmap、unmap_all、
  fork fail 路径写回；fork 复制该属性（仍为页副本）；
- MAP_SHARED PROT_WRITE 需要 fd 可写；ext4 MAP_SHARED 返回 ENOSYS；
- 修复用户 map/unmap 后未失效 TLB 的问题：同一 VA 从 PROT_READ 重新映射为
  PROT_READ|PROT_WRITE 时不再出现 stale read-only TLB #PF；
- 用户测试 `shared-init` -> mmap MAP_SHARED 写 `shared-new` -> munmap ->
  文件读回 `shared-new`；输出 `kt-demo: MAP_SHARED writeback PASS`；
- fake host 仍 179 项 checks；SMP=1/4/8 通过。

#### Stage 8Q — RLIMIT_AS / RLIMIT_DATA 强制执行（完成）

- host mmap 在分配前检查 RLIMIT_AS；brk 增长检查 RLIMIT_DATA 和
  RLIMIT_AS；超限返回 ENOMEM 或旧 brk；
- 用户测试设置 RLIMIT_AS cur=0 后 mmap 得到 -ENOMEM，设置 RLIMIT_DATA
  cur=0 后 brk 增长返回旧 brk，再恢复原 rlimit；
- 输出 `kt-demo: RLIMIT_AS/DATA enforcement PASS`；fake host 仍 179 项；
  SMP=1/4/8 通过。

后续 Stage 8：
- 真正共享页/COW、用户 #PF 按需映射、ext4 shared writeback；
- RLIMIT_STACK/CPU/NPROC 等其他 rlimit、uid/gid 权限；
- siginfo、sigaltstack/sigsuspend；
- futex bitset/requeue/robust/PI、剩余时间；
- execveat/argv[1..]/envp/auxv、通用 ELF 文件；
- 线程组 exit_group/自动回收和 per-thread FS base。

### Stage 9 — Host network（进行中）

#### Stage 9A — host network port 与 AF_UNIX socketpair（完成）

- `syscall_lab_config.h` 新增 `SYSCALL_LAB_ENABLE_NATIVE_NET`；kt-demo 设置
  `SYSCALL_LAB_ENABLE_NET=1`，native net 保持 0；
- `syscall_host.h` 增加 `struct syscall_host_net_ops`（socket/socketpair/
  bind/listen/accept/connect/sendto/recvfrom/shutdown/getsockname/getpeername/
  setsockopt/getsockopt）及 `syscall_lab_set_net_ops()`；
- 库新增 `syscall_host_net.c`/`syscall_host_net.h`：复制用户 sockaddr/data，
  uid 指针经 copy_*_user_bytes；socketpair 先写零以验证用户 sv 可写；
  sendmsg/recvmsg 和未实现 op 返回 ENOSYS；
- `syscall.c` 的 net 分支按 `NATIVE_NET` 选择 native 或 hostnet handler；
- kt-demo `host_fs.c` 增加 `HOST_FS_FD_SOCKET`、8 个 endpoint、双向 256B ring、
  peer/refs/shutdown 状态；支持 socketpair/socket、read/write、sendto/
  recvfrom、poll、shutdown、close、dup/fork copy、fstat/lseek；bind/listen/
  accept/connect 和 setsockopt 返回 ENOSYS；
- 用户测试 socket(AF_UNIX,STREAM)、socketpair、write/read、poll 空/POLLIN、
  sendto/recvfrom、shutdown(SHUT_WR) 后 read==0、close；输出
  `kt-demo: AF_UNIX socketpair PASS`；
- fake host 仍 179 项 checks；SMP=1/4/8 通过。

#### Stage 9B — AF_INET 127.0.0.1 loopback TCP（完成）

- `host_fs_socket` 增加 domain/local_port/peer_port/local_addr/peer_addr、
  listening/connected/backlog 和 8 项 pending 队列；
- bind 支持 0.0.0.0/127.0.0.1、port=0 ephemeral 分配和端口冲突检查；
- listen 支持自动绑定和 backlog 限制；connect 查找 listening endpoint，
  创建 pending server endpoint 并与 client 建立 peer/ring；
- accept 支持阻塞/非阻塞/EAGAIN、accept4 flags、pending→fd 引用转移和
  peer sockaddr 返回；listener 关闭 drain pending；
- getsockname/getpeername/recvfrom 返回 AF_INET sockaddr_in；
- 用户测试覆盖 bind(port 0)、listen、getsockname 取端口、connect、
  accept(peer addr)、双向读写、getpeername(client) == listener port 和
  getsockname(client) 非零端口；
- 关键输出 `kt-demo: AF_INET loopback TCP PASS`；SMP=1/4/8 通过；fake host
  仍 179 项 checks。

#### Stage 9C — AF_INET UDP loopback datagram（完成）

- host_fs_socket 增加 type 和 depth=4、max=256B 的 dgram queue；
- socket(AF_INET,SOCK_DGRAM) 可用；bind 与 TCP 共用端口分配/冲突检查；
- sendto 支持目标 sockaddr，未 bind 自动 ephemeral；按端口找 dgram receiver，
  入队并记录 source address/port；无接收者返回 ECONNREFUSED；
- recvfrom 按数据报出队并返回 source sockaddr；read 等同无地址 recvfrom；
  write 对未连接 dgram 返回 ENOTCONN；poll 支持 POLLIN/POLLOUT；
- 用户测试 server/client 双向 ping/pong、poll POLLIN、source port 和
  client getsockname；输出 `kt-demo: AF_INET UDP loopback PASS`；
- fake host 仍 179 项 checks；SMP=1/4/8 通过。

#### Stage 9D — sendmsg / recvmsg 与 setsockopt（完成）

- 库新增 hostnet msghdr/iovec ABI 和 sendmsg/recvmsg 实现：聚合/分散最多
  8 个 iovec、1024B；msg_name 交给 host sendto/recvfrom；非空 msg_control
  返回 ENOSYS；
- host setsockopt/getsockopt 支持 SOL_SOCKET 的 SO_REUSEADDR/SO_REUSEPORT/
  SO_KEEPALIVE/SO_BROADCAST/SO_SNDBUF/SO_RCVBUF 保存，以及 SO_TYPE/
  SO_DOMAIN/SO_PROTOCOL/SO_ERROR 查询；其他 option 返回 ENOPROTOOPT；
- 用户测试在 TCP 连接上 split iovec sendmsg/recvmsg、SO_REUSEADDR 读写、SO_TYPE
  和 SO_RCVBUF 读写；输出 `kt-demo: sendmsg/recvmsg/setsockopt PASS`；
- fake host 仍 179 项 checks；SMP=1/4/8 通过。

#### Stage 9E — connected UDP 与 MSG_PEEK（完成）

- UDP connect 保存默认 peer（自动 ephemeral 绑定），write/read 和空地址
  sendto 使用 peer；getpeername 对 connected dgram 返回目标；
- stream/dgram recv 支持 MSG_PEEK：复制但不移动 ring head/count 或 dgram
  queue；recvfrom/recvmsg flags 透传；
- 用户测试覆盖 TCP peek 后 recvmsg 得到完整数据、UDP connect 后
  write/sendto/getpeername；输出 `kt-demo: MSG_PEEK PASS` 与
  `kt-demo: connected UDP PASS`；
- fake host 仍 179 项 checks；SMP=1/4/8 通过。

#### Stage 9F — MSG_TRUNC（完成）

- host dgram recv 增加 trunc 参数，MSG_TRUNC 时返回完整 dgram_len 但只复制
  user buffer；MSG_PEEK/MSG_TRUNC 可组合；stream 不变；
- 库 recvfrom 复制长度按用户 buffer 截断、返回 host rc；recvmsg 在 rc 大于
  iov 总容量时设置 msg_flags MSG_TRUNC；
- 用户测试 UDP client 写 8B、server 4B buffer + MSG_TRUNC 读到完整长度 8；
- 输出 `kt-demo: MSG_TRUNC PASS`；fake host 仍 179 项；SMP=1/4/8 通过。

#### Stage 9G — SCM_RIGHTS fd 传递（同进程，完成）

- host net ops 增加 send_fds/recv_fds；socket 增加 4 项 fdmsg queue；
- send_fds 用 hostfs_dup 复制发送者 fd、发送 stream 数据并把新 fd 排到 peer；
- recv_fds 接收数据并返回 fdmsg 中的 fd；owner_fs 不同返回 ENOSYS；
- 库 sendmsg 解析 SCM_RIGHTS cmsg、recvmsg 构造 cmsg 并回写 msg_controllen；
- 用户测试 socketpair 传递 pipe read fd，关闭原 fd 后通过新 fd 读取 pipe；
- 输出 `kt-demo: SCM_RIGHTS PASS`；fake host 仍 179 项；SMP=1/4/8 通过。

#### Stage 9H — 跨进程 SCM_RIGHTS（完成）

- `hostfs_dup_between()` 支持跨 host_fs 复制 fd 对象引用；同 fs 路径保持包装；
- recv_fds 在接收端 fs 为 fdmsg 中每个 fd 分配新 fd、复制对象并释放发送端
  duplicate；owner_fs 不存活时返回 ENOSYS；
- `user_mode_fs_is_live()` 检查 owner host_fs 仍属于活动 process；
- 用户测试 fork child 通过 socketpair SCM_RIGHTS 发送 pipe read fd 给 parent；
  parent recv 后关闭自己的 pipe read，仍能通过新 fd 读取 child 写入的数据；
- 输出 `kt-demo: cross-process SCM_RIGHTS PASS`；fake host 仍 179 项；
  SMP=1/4/8 通过。

#### Stage 9I — MSG_WAITALL（完成）

- host stream recv 增加 MSG_WAITALL 循环：阻塞直到 len/EOF/错误；非阻塞返回
  已有数据；MSG_PEEK 不循环；dgram 忽略；
- 用户测试 worker 线程写 2B、sleep、写 3B；主线程
  recvfrom(5, MSG_WAITALL) 得到 5B "abcde"；
- 输出 `kt-demo: MSG_WAITALL PASS`；fake host 仍 179 项；SMP=1/4/8 通过。

后续 Stage 9：
- SCM_CREDENTIALS、多 cmsg/ancillary truncation；
- MSG_OOB；socket option 实际生效；
- 真实网卡/协议栈（lwIP）评估。

### Stage 10 — Host 文件元数据与链接（进行中）

#### Stage 10A — file metadata / link / statfs（完成）

- `syscall_host_file_ops` 增加 11 个 op：`readlinkat`、`mknodat`、
  `chmodat`、`fchmod`、`chownat`、`fchown`、`utimensat`、`statfs`、
  `fstatfs`、`linkat`、`symlinkat`；
- 新增 `struct syscall_host_timespec`、`struct syscall_host_statfs` 和
  120 字节 `struct kernel_statfs`；
- 恢复 17 个 x86_64 syscall：readlink/readlinkat、mknod/mknodat、
  chmod/fchmod/fchmodat、chown/fchown/fchownat、utimensat、statfs/fstatfs、
  link/linkat/symlink/symlinkat（同时补上 raw 266 `symlinkat` 翻译）；
- `link`/`linkat` 在宿主没有 linkat op 时继续返回 EPERM，保留 dropbear
  回退行为；
- fake host 扩展文件对象模型，239 项 smoke 覆盖全部新 syscall；
- 覆盖计数：169 个 raw 翻译、全功能宏 127 个 handler 路径、默认功能门
  107 个；21 个固定 ENOSYS、21 个显式桩；
- host ops 总数从 95 增至 106，file ops 从 27 增至 38。

后续 Stage 10：
- Stage 10B：身份/进程组/会话；
- Stage 10C：signal/timer/misc、waitid/execveat、sendfile/readahead、
  mount/umount2、xattr 等。

## 审计矩阵

| 阶段 | 关闭项 | 预期结果 |
|---|---|---|
| Stage 0 | 无 | 53 missing include |
| Stage 1 | FS/FD/IO + NET | 37 missing + 5 disabled-module headers |
| Stage 2 | process/exec/fd 清理 | 29 missing + 0 disabled-module headers |
| Stage 3 | native mm + host memory port | 23 missing + 0 disabled-module headers |
| Stage 4A | host system/time/CPU/platform/RT | 19 missing + 0 disabled-module headers |
| Stage 4B | 最小 host current-task + core 切除 | 11 missing + 0 disabled-module headers |
| Stage 4C | 运行库/日志边界 | 8 missing + 0 disabled-module headers |
| Stage 5 | x86 fake host + standalone build | 0 missing（含 host headers）+ smoke 60 checks |
| Stage 6 | 无（新增 kt-demo 宿主接入） | 0 missing（host headers）+ 最小 syscall 在 SMP=1/4/8 通过 |
| Stage 7A | host file/fd 前端，NATIVE_FS 保持关闭 | 0 missing + 78 fake host checks + kt-demo 文件 smoke |
| Stage 7C | lwext4 host 后端（kt-demo） | 0 missing（库审计不变）+ ext4 文件 smoke 在 SMP=1/4/8 通过 |
| Stage 7B | host pipe/poll/select/fcntl/getdents64/eventfd/epoll/ioctl 核心完成 | 0 missing + 166 fake host checks + 文件/事件/TTY smoke |
| Stage 8A | host brk/mmap/munmap | 0 missing（库源未变）+ kt-demo 用户 heap/mmap smoke |
| Stage 8B | host sleep/nanosleep | 0 missing + 179 fake host checks + kt-demo sleep smoke |
| Stage 8C | host mprotect/mremap/sbrk | 0 missing（库源未变）+ kt-demo mm smoke |
| Stage 8D | host fork/wait 与进程继承 | 0 missing + 179 fake host checks + kt-demo fork/wait smoke |
| Stage 8E | host execve | 0 missing + 179 fake host checks + kt-demo execve smoke |
| Stage 8F | host signals | 0 missing + 179 fake host checks + kt-demo signal smoke |
| Stage 8G | CLONE_VM threads + shared VM | 0 missing + 179 fake host checks + kt-demo thread smoke |
| Stage 8H | host futex WAIT/WAKE | 0 missing + 179 fake host checks + kt-demo futex smoke |
| Stage 8I | host rlimit/umask/prctl/times | 0 missing + 179 fake host checks + kt-demo policy smoke |
| Stage 8J | host blocking EINTR + futex signal wake | 0 missing + 179 fake host checks + kt-demo read/futex EINTR smoke |
| Stage 9A | host network port + AF_UNIX socketpair | 0 missing + 179 fake host checks + kt-demo socketpair smoke |
| Stage 9B | AF_INET loopback TCP bind/listen/accept/connect | 0 missing + 179 fake host checks + kt-demo loopback TCP smoke |
| Stage 9C | AF_INET UDP loopback datagrams | 0 missing + 179 fake host checks + kt-demo UDP smoke |
| Stage 9D | sendmsg/recvmsg + SOL_SOCKET options | 0 missing + 179 fake host checks + kt-demo sendmsg/sockopt smoke |
| Stage 9E | connected UDP + MSG_PEEK | 0 missing + 179 fake host checks + kt-demo peek/connected UDP smoke |
| Stage 9F | MSG_TRUNC | 0 missing + 179 fake host checks + kt-demo MSG_TRUNC smoke |
| Stage 9G | same-process SCM_RIGHTS | 0 missing + 179 fake host checks + kt-demo SCM_RIGHTS smoke |
| Stage 9H | cross-process SCM_RIGHTS | 0 missing + 179 fake host checks + kt-demo cross-process SCM_RIGHTS smoke |
| Stage 9I | MSG_WAITALL | 0 missing + 179 fake host checks + kt-demo MSG_WAITALL smoke |
| Stage 8K | RLIMIT_NOFILE + umask enforcement | 0 missing + 179 fake host checks + kt-demo enforcement smoke |
| Stage 8L | SA_RESTART syscall restart | 0 missing + 179 fake host checks + kt-demo SA_RESTART smoke |
| Stage 8M | thread-directed pending signals | 0 missing + 179 fake host checks + kt-demo tkill smoke |
| Stage 8N | per-thread signal mask | 0 missing + 179 fake host checks + kt-demo mask smoke |
| Stage 8O | file-backed MAP_PRIVATE mmap | 0 missing + 179 fake host checks + kt-demo file mmap smoke |
| Stage 8P | MAP_SHARED ramfs writeback + TLB invalidation | 0 missing + 179 fake host checks + kt-demo shared mmap smoke |
| Stage 8Q | RLIMIT_AS / RLIMIT_DATA enforcement | 0 missing + 179 fake host checks + kt-demo rlimit smoke |
| Stage 7+ | 逐个打开 | 每打开一个模块恢复对应测试 |
| Stage 10A | host file metadata / link / statfs | 0 missing + 239 fake host checks |

## 待决策

- 库入口最终是 `syscall_handler(trap_frame_t *)` 还是独立的 canonical request/result；
- 大 switch 继续保留还是转表驱动（表驱动更容易做 capability/feature gate）；
- host ops 的粒度：按子系统一组函数，还是一个 ops 结构体分字段；
- user copy 用页表检查 + 物理拷贝，还是加入异常表 fixup；
- syscall 返回边界由库 callback 处理还是由宿主 arch entry 负责；
- Stage 7A 已选择 host fd/文件接口，原 avatar-next VFS/ext4 实现保留在
  `NATIVE_FS`；是否重新接回 native FS 留待 7C 之后评估。
