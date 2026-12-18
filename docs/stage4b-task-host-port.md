# Stage 4B：最小 current-task host port 与原生 core 切除

Stage 4A 结束后还剩 19 个缺失 include。Stage 4B 处理 task/process/signal 方向：
新增最小 current-task host port，并把 avatar-next 的完整 `kernel/linux/core`
从 active 源码集中移出。

这一阶段的目标不是把完整的 Linux 进程/信号策略移植到宿主，而是先让库有一个
**不依赖具体 `task_t` 的 current-task 视图**，可以独立编译、接入 kt-demo，并
把后续的 process/signal/futex 语义留给 Stage 8 重新接回。

## 新增 host task ops

[`include/syscall_host.h`](../vendor/avatar-next/include/syscall_host.h) 增加
`struct syscall_host_task_ops`：

- `current_pid` / `current_tid` / `current_ppid`；
- `current_uid` / `current_euid` / `current_gid` / `current_egid`；
- `current_is_user_process`；
- `process_count`；
- `current_fs_base` / `set_current_fs_base`（x86_64 TLS）；
- `current_cpu_times`（`getrusage`）；
- `exit_current`（宿主必须实现，不能返回）；
- `yield_current`。

实现位于
[`kernel/linux/syscall_host_task.c`](../vendor/avatar-next/kernel/linux/syscall_host_task.c)。
未注册对应能力时，相关 syscall 明确返回 `-ENOSYS`；不会用 0 ID、0 TLS base 或
0 CPU 时间伪装成功。`exit_current` 是例外：一旦进入 exit 就不能再合法返回。

## 原生 core 开关

[`syscall_lab_config.h`](../vendor/avatar-next/kernel/linux/syscall_lab_config.h)
新增：

```c
#define SYSCALL_LAB_ENABLE_NATIVE_TASK 0
```

- `0`：`kernel/linux/core` 不进入 active library；使用
  `kernel/linux/syscall_host_core.c` 的最小 host-backed handler；
- `1`：恢复原始 avatar-next core（信号、futex、生命周期、wait、rlimit 等）；
- `MM/FS` 以及 `PROC_CREATE/EXEC` 依赖 native task，继续由配置头 `#error` 固定；
- `audit` 在 native task 关闭时排除整个 `kernel/linux/core` 目录。

## 最小 host core 的 syscall 语义

`kernel/linux/syscall_host_core.c` 保持主 switch 的 handler 名字不变，只改变
实现：

| syscall | host-backed 行为 |
|---|---|
| `getpid` / `gettid` / `getppid` / `getuid` / `geteuid` / `getgid` / `getegid` | host task getters |
| `set_tid_address` | 返回 host TID（不实现 futex clear_child_tid） |
| `exit` / `exit_group` | host `exit_current` |
| `sched_yield` | host `yield_current`，未提供则 `-ENOSYS` |
| `getrusage`（SELF/THREAD） | host `current_cpu_times`，未提供则 `-ENOSYS` |
| `arch_prctl(ARCH_SET_FS/GET_FS)` | host TLS base；未提供则 `-ENOSYS` |
| `sysinfo.procs` | host `process_count` |
| `SYS_GETPID` 私有 ABI | host `current_tid`（保持原 ABI 的线程 ID 语义） |
| 其余身份 setter、`getresuid`、`getpgid`、`getsid`、`setsid` | `-ENOSYS` |
| 信号、kill/tkill/tgkill、futex、wait4、nanosleep、clock_nanosleep、rlimit、groups、umask、prctl、robust_list、times、personality | `-ENOSYS` |

原始 `kernel/linux/core` 实现全部保留，只是不再属于 host-backed active 源码集，
后续 Stage 8 可以逐个接回。

## 对 syscall.c 的处理

- host-backed 模式下不再 include `task/*`、`time/itimer.h`、`linux/core/futex.h`
  等；相关 include 放在 `SYSCALL_LAB_ENABLE_NATIVE_TASK` 里保留；
- `syscall_handler` 的 current id / user-process 判定改由 host task ops 提供；
- tracing / strace 使用 host tid；
- per-task `sc_entry_ns`/`stime_ns` 计时只在原生 core 模式存在；host 模式用局部
  单调时间调用 system ops 的 `syscall_latency`；
- `sysinfo.procs` 走 host `process_count`；
- `getrusage` 走 host CPU time；
- `itimer` 和 `sched_set/getaffinity` 属于原生 task 语义，host 模式返回 `-ENOSYS`；
- `ARCH_SET_FS` / `ARCH_GET_FS` 不再直接读写 `task_t->fs_base`；
- `TASK_INFRA_TEST` 入口只在 native task 模式编译；
- 私有 ABI 的 `sys_yield`/`sys_getpid` 也改为 host task ops；
- 另修复了 Stage 4A 留下的 native 模式隐藏依赖：`syscall.c` 的 affinity 分支重新
  在 native 模式 include `task/cpu.h`，`g_num_cpus` 不再隐式缺失。

## 审计结果

```sh
make audit
```

```text
module flags: NATIVE_TASK=0 FS=0 MM=0 NET=0 PROC_CREATE=0 EXEC=0
active source files: 20 (disabled by flags: 43)
resolved include paths: 9
missing include paths: 11
headers behind disabled modules: 0
```

| 阶段 | active files | missing include | disabled-module deps |
|---|---:|---:|---:|
| Stage 0 | 57 | 53 | 0 |
| Stage 1 | 29 | 37 | 5 |
| Stage 2 | 25 | 29 | 0 |
| Stage 3 | 25 | 23 | 0 |
| Stage 4A | 26 | 19 | 0 |
| Stage 4B | 20 | 11 | 0 |

剩余 11 个缺失 include：

| 类别 | 数量 | 内容 |
|---|---:|---|
| 架构 / ABI | 8 | `types.h`、`arch.h`、`exception.h`、`asm.h`、三个架构的 exception 头、`arch/riscv64/satp_utils.h` |
| 基础运行库 | 3 | `arg.h`、`klog.h`、`string.h` |

task 头、`time/itimer.h`、`driver/time.h`、`platform_ops.h`、`rt/rt_latency.h`
都已经从 host-backed active 集中消失。`list.h` 和 `spinlock.h` 随 core 一起移出。

## 编译/符号验证

用 avatar-next 现有通用头临时提供缺失的 arch/runtime 头，对 host-backed active C
文件做 `gcc -c -Werror=implicit-function-declaration`：全部通过。把这些对象用
`ld -r` 合并后，未解析符号只剩：

```text
g_log_level
g_log_module_mask
klog_cpu_id
klog_write
kprintf
my_vsnprintf
```

也就是说，task/exit/identity/futex/signal wait 等 handler 的定义已经完整；下一阶段
只需要处理 logging/string/arg 和架构头，不需要再补 core 符号。

同时用 `SYSCALL_LAB_ENABLE_NATIVE_TASK=1`（FS/MM/NET/PROC_CREATE/EXEC 关闭）编译了
`syscall.c` 和原始 core 文件，确认原始实现仍能通过语法/隐式声明检查。这里只是
语法验证，不等于已经接入 native 构建。

## 下一步 Stage 4C

1. 定义 host log 接口或库内 logging 兼容层；
2. 处理 `arg.h`、`string.h` 的归属（宿主提供或库内实现）；
3. 跑审计，目标只剩架构/ABI host 头；
4. 然后进入 Stage 5：standalone 构建 + fake host smoke test。

完整的 process/signal/futex 策略不在 Stage 5 的最小库范围内；它们保留在
`kernel/linux/core`，由 Stage 8 根据 roadmap 接回。
