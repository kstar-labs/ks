# Stage 4A：时间、CPU、平台和 RT 宿主接口

Stage 4 的最终目标是 task/process、signal、time 的 host port。这里先把和
task 耦合相对低、但被所有 syscall 路径使用的系统服务单独切出来，作为 **Stage 4A**；
真正的 task_t/信号/进程边界留到 Stage 4B。

## 新接口

[`include/syscall_host.h`](../vendor/avatar-next/include/syscall_host.h) 增加
`struct syscall_host_system_ops`，宿主通过 `syscall_lab_set_system_ops()` 注册：

- `monotonic_ns()` / `uptime_ms()`；
- `delay_ms()`；
- `current_cpu()` / `cpu_count()`；
- `syscall_latency()`；
- `reboot()` / `shutdown()`。

实现位于
[`kernel/linux/syscall_host_system.c`](../vendor/avatar-next/kernel/linux/syscall_host_system.c)。
未注册时：时间为 0、delay 为空操作、CPU 为 0、latency 为空操作、重启/关机返回
`-ENOSYS`。

## 修改点

- `syscall_internal.h` 不再 include `driver/time.h`；`kernel_get_ns()` 改走
  `syscall_lab_monotonic_ns()`。
- `syscall.c`：
  - 删除 `task/cpu.h`、`rt/rt_latency.h`、`platform/platform_ops.h` 依赖；
  - `sysinfo` uptime 用 host uptime；
  - `getcpu` 用 host current CPU；
  - syscall latency 统计用 host callback；
  - `reboot`/`shutdown` 改走 host system ops；
  - 自定义 `SYS_SLEEP` 的忙等待改走 host `delay_ms`。
- `syscall_trace.c`：
  - 删除 `driver/time.h`、`task/cpu.h`；
  - CPU id 用 host current CPU；
  - 时间戳用 host uptime；
  - per-CPU 环上限改为库配置 `SYSCALL_LAB_MAX_CPUS`（默认 16，可在编译参数覆盖）。
- `core/futex.c`、`core/resource.c`、`core/sched.c` 的 `timer_get_ns()` 改为
  `kernel_get_ns()`，移除 `driver/time.h` include。
- 原来的平台重启/关机调用现在都通过 host system ops 完成。

## 审计结果

```sh
make audit
```

```text
module flags: FS=0 MM=0 NET=0 PROC_CREATE=0 EXEC=0
active source files: 26 (disabled by flags: 35)
missing include paths: 19
headers behind disabled modules: 0
```

| 阶段 | active files | missing include | disabled-module deps |
|---|---:|---:|---:|
| Stage 0 | 57 | 53 | 0 |
| Stage 1 | 29 | 37 | 5 |
| Stage 2 | 25 | 29 | 0 |
| Stage 3 | 25 | 23 | 0 |
| Stage 4A | 26 | 19 | 0 |

Stage 4A 去掉了 `driver/time.h`、`platform/platform_ops.h`、`rt/rt_latency.h`、
`task/cpu.h` 四个依赖；同时 active 新增了 host system ops 实现文件。

## 剩余 19 个缺失 include

| 类别 | 数量 | 内容 |
|---|---:|---|
| 架构 / ABI | 9 | `types.h`、`arch.h`、`exception.h`、`asm.h`、各架构 exception/mmu 头 |
| task / process | 4 | `task/task.h`、`task/sched.h`、`task/switch.h`、`task/completion.h` |
| task timer | 1 | `time/itimer.h` |
| 基础运行库 | 5 | `klog.h`、`string.h`、`list.h`、`spinlock.h`、`arg.h` |

这些是 Stage 4B 的主战场：剩余任务代码直接访问 `task_t` 的字段并调用
`task_*/sched_*`。特别是 signal/futex/proc_lifecycle 仍深度依赖 avatar-next 的
具体 task 结构，不能只靠一个小的 current-task getter 处理。

## 下一步 Stage 4B

1. 定义 task/process/signal host port；
2. 处理 `task/*`、`time/itimer.h`、信号、futex、进程生命周期；
3. 处理 logging/string/list/spinlock/arg 这些运行库依赖，或把它们明确纳入库实现；
4. 然后进入 Stage 5 的独立编译和 fake host 测试。

Stage 4A 的预处理器验证覆盖了 host（全部模块关闭）和 native（全部模块打开）两种
配置；并确认 active 的 syscall 代码不再出现 `driver/time.h`、`get_current_cpu_id()`、
`platform_reboot()`、`rt_latency_syscall()` 等直接调用。
