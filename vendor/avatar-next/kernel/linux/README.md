# kernel/linux — Linux ABI personality（部分兼容）

这里放的是 **Linux ABI 的策略与入口**，不是通用内核机制。ks 现在是
host-only 库：native 的 core/fs/io/mm/exec 实现已经删除，syscall 通过
host ops 调用宿主。

- `syscall.c` / `syscall_trace.c`：Linux syscall 号空间、分发、strace 式追踪；
- `ks_host_core.c`、`ks_host_task.c`：进程生命周期、信号、调度、futex、exec、wait；
- `ks_host_fs.c`：fd/path/pipe/tty/epoll/mmap 等文件 ABI 前端；
- `ks_host_memory.c`：用户内存访问、brk/mmap/mprotect/mremap host ops；
- `ks_host_net.c`：host-backed socket 前端；
- `net/`：native socket 代码仅暂时保留作参考，不参与构建；
- `mm/pmap_compat.c`：仍参与构建的共享内存兼容 handler。

通用机制不在这里：

- `kernel/task/`：TCB、调度、上下文切换、sleep/wake、completion、mutex；
- `kernel/mm/`：PMM、kmalloc、通用页表/地址空间；
- `kernel/time/`：tick、hrtimer、ITIMER 核心；timer/sleep 字段可被 RT 复用；
- `fs/vfs/`、`net/`：通用 VFS 与网络栈（native net 仅参考保留）。

`include/ks_abi.h` 和 `boot/<arch>/` 里的 syscall 入口是**架构机制**，
保留通用命名；它们只负责把寄存器现场交给本目录的 Linux 分发器。

本目录只实现当前需要的 Linux ABI 子集，不是完整 Linux；完整度分类见
`docs/SYSCALL_IMPLEMENTATION.md`。
