# Stage 3：内存与用户指针 host port

Stage 3 的目标是把库里的用户内存访问和地址空间操作从 avatar-next 的具体 mm
实现中拿出来，交给宿主。原生 mm 实现不删除，按 `SYSCALL_LAB_ENABLE_MM` 保留。

## 开关

[`syscall_lab_config.h`](../vendor/avatar-next/kernel/linux/syscall_lab_config.h)：

```c
#define SYSCALL_LAB_ENABLE_MM 0  /* native mm/brk.c + mm/mmap.c */
```

依赖关系：

```text
FS           -> MM
NET          -> FS
PROC_CREATE  -> FS + MM
EXEC         -> FS + MM
```

原生 `fs/path` 的 copy 函数和原生 mm 的 `brk.c/mmap.c` 在对应模块打开时仍然是
同名实现；关闭时由 host-backed 的 `syscall_host_memory.c` 提供。

## host memory ops

新增 [`include/syscall_host.h`](../vendor/avatar-next/include/syscall_host.h) 和
[`kernel/linux/syscall_host_memory.c`](../vendor/avatar-next/kernel/linux/syscall_host_memory.c)。

宿主通过 `syscall_lab_set_memory_ops()` 注册一个 `struct syscall_host_memory_ops`：

- `copy_from_user` / `copy_to_user` / `copy_string_*` / `user_range_accessible`；
- `total_pages` / `free_pages` / `page_size`；
- `sigret_page`；
- `brk` / `sbrk` / `mmap` / `munmap` / `mprotect` / `mremap`。

未注册对应函数时：

- 用户 copy 返回失败（EFAULT）；
- 地址空间操作返回 `-ENOSYS`；
- `sysinfo` 的内存统计为 0，信号蹦床页为 0。

## 修改点

- `syscall.c`：
  - `mm/user_layout.h`、`mm/mm_vm.h`、`mm/pmm.h` include 按 MM 开关保留；
  - `sysinfo` 的 totalram/freeram/mem_unit 在 MM 关闭时改走 host memory ops；
  - `madvise` 在 MM 关闭时明确返回 `-ENOSYS`，不再静默返回成功；
  - UART `signal_check_uart()` polling 按 FS 关闭；
  - strace 日志中的 `heap`/`mmap_next` 字段按 MM 关闭。
- `core/signal.c`：
  - x86 的固定 signal restorer 页在 MM 关闭时来自 host 的 `sigret_page`；
  - `mm/user_layout.h` include 按 MM 开关保留。
- `core/proc_lifecycle.c`：
  - clone/exec 使用的 mm include 按 `PROC_CREATE || EXEC` 保留；
  - 两个开关都关闭时不再拉入任何 mm 头。
- `mm/pmap_compat.c`：
  - `arch_prctl(ARCH_GET_FS)` 不再直接 `*(uint64_t *)addr = fs_base`，改为
    `copy_to_user_bytes()`，坏用户指针返回 `EFAULT`，不会把内核态 #PF 带进来。
- `mm/brk.c` 和 `mm/mmap.c`：
  - MM 关闭时不在 active library source set；
  - 同名符号改由 host-backed wrapper 提供；
  - 原始文件保留，MM 打开时可恢复。

## 审计结果

```sh
make audit
```

```text
module flags: FS=0 MM=0 NET=0 PROC_CREATE=0 EXEC=0
active source files: 25 (disabled by flags: 35)
missing include paths: 23
headers behind disabled modules: 0
```

| 阶段 | active files | missing include | disabled-module deps |
|---|---:|---:|---:|
| Stage 0 | 57 | 53 | 0 |
| Stage 1 | 29 | 37 | 5 |
| Stage 2 | 25 | 29 | 0 |
| Stage 3 | 25 | 23 | 0 |

Stage 3 去掉的 6 个 include 全是 mm：`mm/kmalloc.h`、`mm/mm_vm.h`、`mm/pmm.h`、
`mm/shared_page.h`、`mm/user_layout.h`、`mm/vm_user.h`。

用预处理器检查 active 的 `syscall.c`、`signal.c`、`proc_lifecycle.c` 后，`pmm_`、
`mm_vm_`、`USER_SIGRET_PAGE`、`shared_page_` 等符号在 MM 关闭时不再出现；
`syscall_host_memory.c` 中 copy/brk 的 host wrapper 定义可见。

## 剩余 23 个缺失 include

| 类别 | 数量 | 内容 |
|---|---:|---|
| 架构 / ABI | 9 | `types.h`、`arch.h`、`exception.h`、`asm.h`、各架构 exception/mmu 头 |
| task / process / RT | 6 | `task/task.h`、`cpu.h`、`sched.h`、`switch.h`、`completion.h`、`rt_latency.h` |
| driver / platform / time | 3 | `driver/time.h`、`time/itimer.h`、`platform_ops.h` |
| 基础运行库 | 5 | `klog.h`、`string.h`、`list.h`、`spinlock.h`、`arg.h` |

## 当前行为边界

- Stage 3 后，active syscall 代码不再直接 include 任何 `mm/*` 实现头；
- brk/mmap/munmap/mprotect/mremap 通过 host memory ops，宿主未注册时返回 `ENOSYS`；
- 用户内存访问统一通过 host copy port；
- 内存信息、signal 返回页也从 host 获取；
- 原生 mm 代码仍完整保留，设置 `SYSCALL_LAB_ENABLE_MM=1` 可恢复；但此时需要同时
  满足 FS 等模块的依赖；
- 还没有独立编译目标和 fake host 测试，仍按 roadmap 后续阶段完成。

下一步是 Stage 4：把 current task/process、信号、time/RT 和日志/锁等宿主服务也
收敛到 host ops，并清掉剩余 task/time/arch 依赖。
