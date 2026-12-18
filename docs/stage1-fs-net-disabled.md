# Stage 1：关闭文件系统 / 网络入口后的依赖

Stage 1 的目标不是实现 syscall，而是先把与 syscall 库无关的子系统从入口上关掉，
确认剩下的代码到底还依赖什么。

配置在 [`vendor/avatar-next/kernel/linux/syscall_lab_config.h`](../vendor/avatar-next/kernel/linux/syscall_lab_config.h)：

```c
#define SYSCALL_LAB_ENABLE_FS 0
#define SYSCALL_LAB_ENABLE_NET 0
```

- `SYSCALL_LAB_ENABLE_FS`：关闭 `kernel/linux/fs` 和 `kernel/linux/io`，包括 fd、路径、
  VFS、文件/目录、pipe/tty/pty、poll/select/epoll/eventfd 等入口；
- `SYSCALL_LAB_ENABLE_NET`：关闭 `kernel/linux/net`，包括 socket、ksocket、netlink、
  lwIP 相关入口。

## 入口怎么关的

`kernel/linux/syscall.c` 中对应 include 和 case 都用 `#if SYSCALL_LAB_ENABLE_*` 包住，
原始代码全部保留：

- 文件描述符到 eventfd 的大块 case 用 `SYSCALL_LAB_ENABLE_FS` 包住；
- socket 到 socketpair 的 case 用 `SYSCALL_LAB_ENABLE_NET` 包住；
- chmod/chown、xattr、utimensat、mount/umount2、msync、statfs 等也按 FS 关闭；
- x86 翻译里的 `msync` 在 FS 关闭时返回 `SYSCALL_STUB_ENOSYS`；
- 由于对应 case 不编入，当前实现中这些 syscall 会落到 default 分支并返回 `-ENOSYS`。

这不是最终形态：后续会把“已关闭子系统”变成一个明确的 syscall 表项/返回值，
而不是依赖 default 的 `Unknown syscall` 日志。当前先记录依赖删减结果。

另外，Avatar 私有 ABI、`TASK_INFRA_TEST` 条件代码还在原来的 `syscall.c` 里；它们
不属于 Linux ABI 库，在后续 Stage 5 清理。审计脚本不展开任意预处理器条件，因此
`task/completion.h` 这类 test-only 依赖和 AArch64/RISC-V 专用头会保守地计入。

## 审计结果

运行：

```sh
make audit
```

当前输出摘要：

```text
module flags: {'SYSCALL_LAB_ENABLE_FS': 0, 'SYSCALL_LAB_ENABLE_NET': 0}
active source files: 29 (disabled by flags: 29)
resolved include paths: 13
missing include paths: 37
headers behind disabled modules: 5
```

与 Stage 0 基线相比，missing include 从 53 降到 37；同时剩下的 active 代码仍然引用了
5 个已关闭模块的头。

### 37 个缺失 include 的分类

| 类别 | 数量 | 内容 |
|---|---:|---|
| 架构 / ABI / trap frame | 9 | `types.h`、`arch.h`、`exception.h`、`asm.h`、各架构 `exception.h`、x86/RISC-V mmu 头 |
| task / process / 信号 / RT | 7 | `task/task.h`、`cpu.h`、`sched.h`、`switch.h`、`completion.h`、`rt_latency.h`、`rt_worker.h` |
| 内存 / mm | 7 | `pmm.h`、`kmalloc.h`、`mm_vm.h`、`vm_user.h`、`user_layout.h`、`shared_page.h`、`elf_image.h` |
| 文件系统残留 | 3 | `ext4.h`、`ext4_types.h`、`fs/vfs.h` |
| driver / platform / time | 4 | `driver/time.h`、`driver/npu.h`、`driver/tcm.h`、`platform_ops.h` |
| 基础运行库 | 7 | `klog.h`、`string.h`、`list.h`、`spinlock.h`、`arg.h`、`elf.h`、`time/itimer.h` |

### 5 个仍被 active 文件引用的已关闭模块头

| 头 | 使用者 |
|---|---|
| `linux/fs/char/pipe.h` | `kernel/linux/core/proc_lifecycle.c` |
| `linux/fs/char/pty.h` | `kernel/linux/core/proc_lifecycle.c` |
| `linux/fs/fd/fd_pool.h` | `kernel/linux/core/proc_lifecycle.c`, `kernel/linux/mm/mmap.c` |
| `linux/fs/path/path.h` | `kernel/linux/core/proc_lifecycle.c` |
| `linux/net/ksocket.h` | `kernel/linux/core/proc_lifecycle.c` |

另外：

- `kernel/linux/core/proc_lifecycle.c` 和 `kernel/linux/exec/elf_loader.c` 仍然使用 `ext4.h`；
- `kernel/linux/mm/mmap.c` 仍然使用 `fs/vfs.h`。

## 结论

FS 和 network **不是被 syscall 入口隔离的独立模块**：

1. 进程退出/清理路径（`proc_lifecycle.c`）直接依赖 pipe、pty、fd 表、路径和 ksocket；
2. exec/ELF 加载直接依赖 ext4；
3. mmap 直接依赖 fd 表和 VFS。

因此，Stage 1 只能把“网络/文件系统类 syscall 的入口”关掉，不能得到干净的核心依赖。
下一步必须处理进程生命周期/exec 和 mm 里的这些交叉引用，否则 syscall 库仍然拖着一半
文件系统、网络和进程实现。

用空 stub 头做过 `gcc -E` 验证：`FS=0/NET=0` 时 active 的 `syscall.c` 中没有
read/socket/utimensat/epoll/chmod handler 调用；`FS=1/NET=1` 时这些调用恢复，
说明 `#if` 是可逆的，而不是把代码删掉。

Stage 2 的切入点和验收标准见 [ROADMAP.md](../ROADMAP.md)。
