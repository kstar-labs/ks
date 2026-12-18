# syscall-lab 缺失依赖盘点（Stage 0 基线）

> 这是 **Stage 0**（FS/FD/IO 和网络都按启用计算）的基线盘点。
> 当前 Stage 7A/7B/7C、Stage 8A/8B/8C/8D/8E/8F/8G/8H/8I/8J/8K/8L/8M/8N/8O/8P/8Q
> 与 Stage 9A/9B/9C/9D/9E/9F/9G/9H/9I 已完成 standalone 构建、x86_64 fake host、
> 179
> 项 syscall
> smoke check、kt-demo
> 接入、host file/fd 前端、pipe/poll/select/epoll/eventfd、fcntl、getdents64
> （ramfs + ext4 目录）、最小 TTY ioctl、host brk/mmap/munmap/mprotect/mremap、
> host nanosleep/clock_nanosleep、host fork/wait、host execve、host signal、
> host CLONE_VM threads、host futex WAIT/WAKE、host task policy、host network
> port/AF_UNIX socketpair、AF_INET loopback TCP/UDP、connected UDP、MSG_PEEK、
> sendmsg/recvmsg、基础 SOL_SOCKET option、host blocking EINTR、SA_RESTART、
> thread-directed pending signal、per-thread signal mask、file-backed MAP_PRIVATE
> mmap、ramfs MAP_SHARED writeback、RLIMIT_NOFILE/umask/AS/DATA enforcement、
> MSG_TRUNC、MSG_WAITALL、same/cross-process SCM_RIGHTS 和 lwext4 `/ext4/`
> RAM blockdev；结果见
> [stage5-standalone-build.md](stage5-standalone-build.md)、
> [stage6-kt-demo-host.md](stage6-kt-demo-host.md)、
> [stage7a-host-fs.md](stage7a-host-fs.md)、
> [stage7b-host-io.md](stage7b-host-io.md) 与
> [stage7c-lwext4.md](stage7c-lwext4.md)、
> [stage8a-user-memory.md](stage8a-user-memory.md)、
> [stage8b-host-sleep.md](stage8b-host-sleep.md)、
> [stage8c-mm-protection.md](stage8c-mm-protection.md)、
> [stage8d-host-fork.md](stage8d-host-fork.md)、
> [stage8e-host-exec.md](stage8e-host-exec.md)、
> [stage8f-host-signal.md](stage8f-host-signal.md)、
> [stage8g-host-thread.md](stage8g-host-thread.md)、
> [stage8h-host-futex.md](stage8h-host-futex.md)、
> [stage8i-host-task-policy.md](stage8i-host-task-policy.md)、
> [stage8j-host-eintr.md](stage8j-host-eintr.md)、
> [stage9a-host-socket.md](stage9a-host-socket.md) 与
> [stage9b-host-loopback-tcp.md](stage9b-host-loopback-tcp.md) 与
> [stage9c-host-udp.md](stage9c-host-udp.md) 与
> [stage9d-sendmsg-sockopt.md](stage9d-sendmsg-sockopt.md) 与
> [stage9e-connected-udp-peek.md](stage9e-connected-udp-peek.md) 与
> [stage8k-rlimit-umask-enforce.md](stage8k-rlimit-umask-enforce.md) 与
> [stage8l-sa-restart.md](stage8l-sa-restart.md) 与
> [stage8m-thread-signal.md](stage8m-thread-signal.md) 与
> [stage9f-msg-trunc.md](stage9f-msg-trunc.md) 与
> [stage9g-scm-rights.md](stage9g-scm-rights.md) 与
> [stage9h-cross-scm-rights.md](stage9h-cross-scm-rights.md) 与
> [stage8n-per-thread-mask.md](stage8n-per-thread-mask.md) 与
> [stage8o-file-mmap.md](stage8o-file-mmap.md) 与
> [stage8p-shared-mmap.md](stage8p-shared-mmap.md) 与
> [stage8q-rlimit-as-data.md](stage8q-rlimit-as-data.md) 与
> [stage9i-msg-waitall.md](stage9i-msg-waitall.md)；Stage 4C
> 的日志/控制台与 C 运行时边界见 [stage4c-runtime-host-port.md](stage4c-runtime-host-port.md)；
> Stage 4B 的
> minimal current-task/core 切除见 [stage4b-task-host-port.md](stage4b-task-host-port.md)；
> Stage 4A 的 host system ops 见 [stage4a-system-host-port.md](stage4a-system-host-port.md)；
> Stage 3 的历史报告
> 见 [stage3-memory-host-port.md](stage3-memory-host-port.md)；更早的 Stage 2/1
> 见 [stage2-process-exec-fd-cut.md](stage2-process-exec-fd-cut.md) 和
> [stage1-fs-net-disabled.md](stage1-fs-net-disabled.md)；路线见
> [ROADMAP.md](../ROADMAP.md)。

来源：avatar-next commit `42698f9527ad1c6cfb1f95b07dfd2990de4d37e7`。

本次拷贝包含：

- `kernel/linux/**`：Linux ABI personality 的实现（48 个 C/H，约 17.8k 行）；
- `include/linux/**`；
- `include/syscall_abi.h` 和三个架构的 `syscall_abi.h`；
- `boot/x86_64/syscall_wrapper.S`；
- `docs/SYSCALL_IMPLEMENTATION.md` 及 x86 syscall 栈 bugfix 记录。

`kernel/linux/syscall.c` 是策略和分发层，不是独立实现：它的主 switch 直接调用
`core/`、`fs/`、`io/`、`mm/`、`net/`、`exec/`，而这些模块又直接依赖 avatar-next
的通用内核对象。因此当前拷贝可以用于阅读和裁剪，但不能直接编译成可链接库。

## 审计口径

`make audit` 扫描 `vendor/avatar-next` 下所有 `.c/.h/.S` 的 `#include`，按
`kernel/` 和 `include/` 两个根查找；找不到的头文件列出如下。审计按文件系统布局
判断，不展开 `#if ARCH_*`，所以多架构头文件也会被计入。

当前结果：**53 个缺失 include**。这些缺口的类别如下。

## 1. 架构 / ABI / trap frame（9）

```text
arch.h
arch/aarch64/exception.h
arch/riscv64/exception.h
arch/riscv64/satp_utils.h
arch/x86_64/exception.h
arch/x86_64/mmu.h
asm.h
exception.h
types.h
```

其中 `include/syscall_abi.h` 和 `syscall_wrapper.S` 依赖 `trap_frame_t`、架构异常
入口、per-CPU `cpu_t` scratch 栈、GDT/TSS 与 SYSCALL/SYSRET 初始化。demo 目前已有
ring3/SYSCALL/iret 和 per-process root，但 TSS/syscall 栈仍是 CPU0 全局状态，也还没有
signal frame、用户异常恢复和 per-CPU syscall 栈。

## 2. task / process / 信号 / 调度（7）

```text
task/task.h
task/cpu.h
task/sched.h
task/switch.h
task/completion.h
rt/rt_latency.h
rt/rt_worker.h
```

`syscall.c` 直接使用 `task_current()`、`mm` 指针、任务退出、等待/唤醒、信号投递、
RT latency 和调度器。`syscall_trace.c` 还要按 CPU 查 `AVATAR_MAX_CPUS` 和 per-CPU
环形缓冲。

kt 已经提供了通用 task/调度/等待队列/timer/mutex，但它没有 Linux 的 PID/TID、
signal pending/blocked、exit/signal 投递、fd 和 `current->mm` 语义；这些不能靠改个
类型名直接复用。

## 3. 内存 / VMA / 用户地址空间（8）

```text
mm/elf_image.h
mm/kmalloc.h
mm/mm_vm.h
mm/page.h
mm/pmm.h
mm/shared_page.h
mm/user_layout.h
mm/vm_user.h
```

`mm/user_layout.h`、`mm_vm.h`、`vm_user.h`、`pmm.h`、`shared_page.h` 等不仅提供
物理页，还提供进程的 mm、用户 VMA、`brk`/`mmap`/缺页、共享页和静态 PIE 装载
所需的用户地址空间语义。

km 已有页表、PMM、buddy/slab 和 vmalloc；demo 有每进程 root 和 static PIE loader。
但还没有 `mm_struct`/VMA、用户页缺页、brk/mmap/munmap/mprotect、COW、用户地址
访问异常恢复。`copy_from_user` 目前也只在 demo 的 syscall 代码里做“页面已映射”
检查的雏形，不合入 linux ABI 模块的 API。

## 4. 文件 / VFS / ext4（8）

```text
ext4.h
ext4_errno.h
ext4_types.h
fs/kernel_stat.h
fs/loop.h
fs/process_fs.h
fs/vfs.h
vfs/vfs_internal.h
```

syscall 中的 `openat/read/write/close/fstat/lseek/getcwd/statfs/...` 需要 fd 表、
路径解析、文件/目录对象和挂载点；avatar-next 直接绑定 lwext4 的 `ext4_*` API。
demo 当前没有任何 fd/文件/文件系统模型，也没有 VFS 或 inode 抽象。

## 5. 网络 / lwIP（7）

```text
lwip/ip.h
lwip/ip_addr.h
lwip/netif.h
lwip/raw.h
lwip/tcp.h
lwip/udp.h
net/net.h
```

socket 相关 syscall 直接调用 ksocket/netlink 和 lwIP 类型；这些可以第一轮不接，
让对应 syscall 返回 `ENOSYS`。

## 6. driver / platform / time（7）

```text
driver/dma_buf.h
driver/fd_ops.h
driver/npu.h
driver/serial.h
driver/tcm.h
driver/time.h
platform/platform_ops.h
```

包括字符设备/tty/串口、timer、平台重启/关机、DMA/npu/tcm 扩展。`syscall.c` 还
依赖 `driver/time.h` 取时间、`platform_ops.h` 做 reboot/shutdown。

## 7. 基础库 / 运行时（7）

```text
arg.h
elf.h
klog.h
list.h
spinlock.h
string.h
time/itimer.h
```

`klog`、`string`、`list`、`spinlock`、`arg` 和 ELF 定义属于内核运行库和通用头；
syscall 模块到处使用 `klog_*`、链表、锁和字符串操作。这些名字/语义需要映射到 demo
自己的实现或提供兼容层。

## 还缺什么（比头文件更关键）

1. **host 接口层**：当前模块绑定的是 avatar-next 的具体类型与全局状态：
   `task_t`、`mm_struct`、`vfs`、lwIP、lwext4。库化时应定义 host 操作表，例如
   current process、用户内存 copy、fd/file 操作、signal、time、network；syscall
   实现不应直接引用宿主内核。
2. **统一编号策略**：当前 x86 syscall 号先被翻译成 AArch64/RISC-V 使用的内部号，
   并且 open/stat/access/readlink 等会原地重排参数。保留该机制时，需要明确库的
   规范编号空间和每个架构的翻译表。
3. **syscall 返回边界**：avatar-next 在 handler 中开中断、在返回用户态前统一做
   调度检查和 pending signal 投递；demo 目前 syscall 处理期间关中断，没有 signal
   frame 和 user exception fixup。
4. **用户指针安全**：`copy_from_user`/`copy_to_user` 需要跨页、权限、映射检查和
   EFAULT 语义；syscall 模块里有大量用户指针参数，不能只靠“当前 demo 的写路径”
   里的映射检查。
5. **不返回 syscall**：`exit`/`execve` 会设置任务状态或重建用户帧，调用链不会
   返回到普通 dispatcher 返回处；库化接口需要显式建模这种“noreturn”路径。
6. **构建边界**：现在没有 host stub、public header 或 standalone build。下一步
   要么先定义 host ops 并给缺失子系统 stub，要么先在 x86_64 上保留 ABI/分发层
   并让未实现的 syscall 返回 `ENOSYS`。
