# syscall-lab 阶段完成汇总（Stage 7–9I）

本文件汇总本轮长期目标的完成证据与已知边界。HEAD 对应
`a3767d9 feat: add MSG_WAITALL for stream sockets`。

## 目标映射

### Stage 7：host fd/文件系统接口

- 库通过 `syscall_host_file_ops` 把 FS/FD/IO 接到宿主，不再直接使用内核 mm；
- host fd/ramfs：openat/read/write/close/fstat/lseek、mkdir/unlink/rename、
  fcntl/getdents64、pipe/poll/readv/writev、eventfd/select/epoll、TTY ioctl；
- lwext4 作为磁盘文件系统后端挂载在 `/ext4/`，启动时在 RAM blockdev 上
  格式化（无 journal，无真实磁盘驱动）；
- console/ramfs 与 ext4 的 stat/read/write/dup/fork 路径均已接入。

### Stage 8：进程、exec、mm、signal、futex

- brk/sbrk/mmap/munmap、mprotect/mremap、nanosleep/clock_nanosleep；
- fork/wait4、execve、clone thread、futex wait/wake、rlimit/umask/prctl/times；
- host blocking I/O/futex/sleep 的 EINTR、SA_RESTART syscall 重启；
- 线程定向 pending signal（tkill/tgkill）、per-thread signal mask；
- 文件映射：MAP_PRIVATE file-backed eager 映射、ramfs MAP_SHARED 写回；
- RLIMIT_NOFILE、umask、RLIMIT_AS、RLIMIT_DATA 强制执行；
- 用户 map/unmap 路径的 TLB 失效修复。

### Stage 9：host network

- host network port 与 AF_UNIX socketpair；
- AF_INET 127.0.0.1 loopback TCP；
- AF_INET UDP loopback、connected UDP、MSG_PEEK；
- sendmsg/recvmsg、SOL_SOCKET 基础 option；
- MSG_TRUNC；
- SCM_RIGHTS 同进程与跨进程 fd 传递；
- stream MSG_WAITALL。

## 库与宿主边界

- 库保持 standalone 构建；x86 kt-demo 使用 `SYSCALL_LAB_ENABLE_FS=1`、
  `PROC_CREATE=1`、`EXEC=1`、`NET=1`，native FS/net/task 模块关闭；
- 宿主通过 `syscall_host.h` 的 memory/file/task/net/system/log ops 提供实现；
- km 仍是独立 STB 单头（0.3.0），不依赖 kt；
- 被关闭的 avatar-next 原始实现均以 `#if` 保留，未删除。

## 最终验证

最终轮重新执行：

```text
cd syscall-lab && make clean && make
fake host smoke: PASS (179 checks, 0 failures)

cd syscall-lab && make audit
active source files: 28 (excluded by flags/arch: 45)
resolved include paths: 19
host-resolved include paths: 5
missing include paths: 0
headers behind disabled modules: 0

cd kt-demo && make clean && make SMP=1 && make run SMP=1
cd kt-demo && make clean && make SMP=4 && make run SMP=4
cd kt-demo && make clean && make SMP=8 && make run SMP=8
```

三组 SMP 均输出 `kt-demo: PASS` 和 `[host] kt-demo passed under QEMU`。

## 已知边界（后续 ROADMAP 项）

- 无线程组 `exit_group` 强制终止/自动回收；线程由测试宿主 join；
- signal `frame_sp` 仍是进程共享，actions/pending 仍共享；
- 无 siginfo/SA_SIGINFO、sigaltstack/sigsuspend、进程组；
- 无用户 #PF 按需映射/COW；file-backed mmap 为 eager；MAP_SHARED 只支持
  ramfs，无 ext4 回写、msync 或真正共享页；
- RLIMIT_STACK/CPU/NPROC 等仍只是策略字段；uid/gid 权限未实现；
- futex 仅 wait/wake，无 bitset/requeue/robust/PI；
- execve 仅只读 `/demo`、只传 argv[0]，无 execveat/envp/auxv；
- 网络是内存 loopback 模型，无真实 TCP/IP 状态机或网卡；无 AF_INET6、
  SCM_CREDENTIALS、MSG_OOB；SCM_RIGHTS 要求发送进程在 recv 时尚未 reaped；
- 用户任务固定在 CPU0；无 SMP 文件锁；无完整线程组生命周期。

## 结论

目标的 Stage 7 host fd/FS 接口、Stage 8 进程/exec/mm/signal/futex 主体、
Stage 9 网络主体、lwext4 集成、库/宿主边界和逐阶段构建/测试/依赖审计均已完成；
后续 ROADMAP 项作为已知边界保留。
