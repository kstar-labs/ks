# Stage 8B：host nanosleep / clock_nanosleep

Stage 8B 给 host task port 增加可阻塞的单调时间睡眠，并用它接回
`nanosleep(2)` 与 `clock_nanosleep(2)`。这为后续信号打断（EINTR）和更完整的
任务策略提供基础阻塞原语。

## host task port

[`syscall_host.h`](../vendor/avatar-next/include/syscall_host.h) 的
`struct syscall_host_task_ops` 新增：

```c
int (*sleep_until_ns)(uint64_t deadline_ns);
```

[`syscall_host_task.c`](../vendor/avatar-next/kernel/linux/syscall_host_task.c)
提供 `syscall_lab_sleep_until_ns()` 包装；宿主未注册时返回 `-ENOSYS`。

## 库侧实现

[`syscall_host_core.c`](../vendor/avatar-next/kernel/linux/syscall_host_core.c)：

- `nanosleep`：
  - 复制并校验用户 `timespec`；
  - `deadline = syscall_lab_monotonic_ns() + duration`，调用 host
    `sleep_until_ns`；
  - 成功后写回 `{0,0}` 的 remaining；
- `clock_nanosleep`：
  - 校验 clockid（目前接受 CLOCK_REALTIME/CLOCK_MONOTONIC）和 request；
  - 相对时间按 monotonic 加 duration，`TIMER_ABSTIME` 直接把目标值当
    monotonic deadline；
  - 相对模式下写回 remaining；绝对模式不写；
- 时间计算带 `uint64_t` 溢出保护；无 host sleep 时返回 `-ENOSYS`；
- Stage 8B 时没有信号打断；Stage 8J 已补 EINTR（仍不填 remaining）。

## kt-demo 宿主

[`host/user_mode.c`](../host/user_mode.c) 注册：

```c
static int host_sleep_until_ns(uint64_t deadline_ns)
{
    uint64_t flags = kt_port_irq_save();
    kt_port_irq_enable();
    kt_task_sleep_until_ns(deadline_ns);
    kt_port_irq_restore(flags);
    return 0;
}
```

即用 kt 的 hi-res 绝对睡眠阻塞当前用户任务，返回后恢复 syscall 入口的关中断
状态。当前用户任务仍 pin 在 CPU0，睡眠期间其他 CPU/CPU0 任务可继续运行。

## 验证

- fake host 增加确定性 sleep hook 与 `nanosleep`/`clock_nanosleep` 检查；
  smoke test 变为 **179 checks**；
- 用户测试：
  - `nanosleep(2ms)` 并测量 elapsed >= 1ms，remaining 为 `{0,0}`；
  - `clock_nanosleep(CLOCK_MONOTONIC, 0, 1ms)` 和
    `clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, now+1ms)`；
  - 关键输出：

```text
kt-demo: nanosleep/clock_nanosleep PASS
```

- SMP=1/4/8 均通过；库审计仍为 active 26、missing 0、disabled-module deps 0。

## 边界与后续

- CLOCK_REALTIME 的绝对时间目前按 monotonic deadline 解释；宿主 system port
  还没有 wall-clock 时间源；
- Stage 8J 已补 EINTR；中断时 remaining 填充和 SA_RESTART 尚未实现；
- Stage 8B 时点尚未接入 `times`、rlimit、umask、prctl、wait 等任务策略（wait
  由 Stage 8D 接入，其余仍在后续）；
- Stage 8C 已补入 mprotect/mremap，Stage 8D 已补入 host fork/wait，Stage 8E
  已补入 host execve，Stage 8F 已补入 host signal，Stage 8G 已补入 CLONE_VM
  线程；下一步继续 Stage 8：futex、rlimit/times/umask/prctl。
