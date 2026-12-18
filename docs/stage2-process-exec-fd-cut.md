# Stage 2：进程 / exec / fd 清理边界

Stage 1 后，虽然 FS/FD/IO 和 NET 的 syscall case 已经关闭，但 active 代码仍然通过
进程清理、exec 和 mmap 引用它们。Stage 2 的目标就是清掉这些残留。

## 新增开关

[`syscall_lab_config.h`](../vendor/avatar-next/kernel/linux/syscall_lab_config.h)：

```c
#define SYSCALL_LAB_ENABLE_PROC_CREATE 0  /* clone/fork/vfork */
#define SYSCALL_LAB_ENABLE_EXEC        0  /* execve/execveat + kernel/linux/exec */
```

当前阶段 dependency：

```text
PROC_CREATE -> FS
EXEC        -> FS
NET         -> FS
```

违反依赖会在配置头里直接 `#error`。

## 修改点

### `core/proc_lifecycle.c`

- FS/FD/net/exec include 全部按开关包住，原 include 保留；
- `sys_exit()` 里的 fd 清理循环用 `SYSCALL_LAB_ENABLE_FS` 包住；FS 关闭时把 fd
  释放留给 host，exit 的其余流程继续保留；
- `exec_copy_vector()`、`execve_common()`、`sys_execve()`、execve/execveat handler
  用 `SYSCALL_LAB_ENABLE_EXEC` 包住；
- `clone_handler()`（fork/vfork/pthread 线程创建）用
  `SYSCALL_LAB_ENABLE_PROC_CREATE` 包住；
- 原始实现没有删除。

### `kernel/linux/exec/`

`SYSCALL_LAB_ENABLE_EXEC=0` 时，`kernel/linux/exec/` 和 `include/linux/exec.h` 不再
属于 active library source set。`execve/execveat` 在 `syscall.c` 的 case 也不再编入，
会走 default 返回 `-ENOSYS`。

### `mm/mmap.c`

- 文件映射路径依赖 fd/VFS/设备映射，整个 `!(flags & MAP_ANONYMOUS)` 分支用
  `SYSCALL_LAB_ENABLE_FS` 包住；
- FS 关闭时，非匿名 `mmap` 返回 `-ENOSYS`，匿名映射继续保留；
- `fd_pool`、`fs/vfs`、`driver/npu`、`rt/worker`、`driver/tcm` include 随 FS 关闭；
- TCM 映射 helper 也用 FS 开关包住；
- 原始逻辑没有删除。

### `syscall.c`

- 自定义 `SYS_EXECVE`、Linux `clone`、`execve`、`execveat` case 分别按
  `EXEC`/`PROC_CREATE` 开关保留；
- 关闭时这些 syscall 落到 default，返回 `-ENOSYS`。

## 审计结果

```sh
make audit
```

```text
module flags: FS=0 NET=0 PROC_CREATE=0 EXEC=0
active source files: 25 (disabled by flags: 33)
missing include paths: 29
headers behind disabled modules: 0
```

变化：

| 阶段 | active files | missing include | disabled-module deps |
|---|---:|---:|---:|
| Stage 0 | 57 | 53 | 0 |
| Stage 1 | 29 | 37 | 5 |
| Stage 2 | 25 | 29 | 0 |

`ext4.h`、`ext4_types.h`、`fs/vfs.h`、`driver/npu.h`、`driver/tcm.h`、
`rt/rt_worker.h` 不再出现在 active 依赖里。

## 剩余 29 个缺失 include

| 类别 | 数量 | 内容 |
|---|---:|---|
| 架构 / ABI | 9 | `types.h`、`arch.h`、`exception.h`、`asm.h`、各架构 exception/mmu 头 |
| task / process / RT | 6 | `task/task.h`、`cpu.h`、`sched.h`、`switch.h`、`completion.h`、`rt_latency.h` |
| mm | 6 | `pmm.h`、`mm_vm.h`、`vm_user.h`、`user_layout.h`、`shared_page.h`、`kmalloc.h` |
| driver / platform / time | 3 | `driver/time.h`、`time/itimer.h`、`platform_ops.h` |
| 基础运行库 | 5 | `klog.h`、`string.h`、`list.h`、`spinlock.h`、`arg.h` |

审计没有展开 `TASK_INFRA_TEST`、`ARCH_RISCV64` 等条件，因此这些数字仍偏保守；
例如 `task/completion.h` 来自 test-only 条件，AArch64/RISC-V 的 exception 头也不属于
x86 目标。按当前阶段只关心“有没有重新拉回已关闭的 FS/网络模块”，结果为 0。

## 当前行为

- FS/NET/exec/clone 的全部 Linux syscall 入口不编入，落到 default 返回 `-ENOSYS`；
- FS 关闭时，非匿名 `mmap` 返回 `-ENOSYS`；
- FS 关闭时，`exit` 不执行 fd 清理（fd 清理属于后续的 host fd port）；
- 匿名 `mmap`、getpid/gettid、yield、exit、uname、clock_gettime 等不依赖 FS/exec 的入口
  仍然保留；
- 尚未把 default 的 `Unknown syscall` 日志替换为显式 disabled 表项，该工作按 roadmap
  放在后续 syscall core 阶段。

## 下一步

Stage 3：内存与用户指针边界。当前剩余依赖里 mm 相关和 host 类依赖占主体，下一步
要把 `pmm/mm_vm/vm_user/user_layout` 和 user copy 收进 host port，同时清理
`mm/brk.c`、`mm/mmap.c` 的具体实现依赖。
