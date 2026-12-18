# Stage 8M：线程定向 pending signal（tkill/tgkill）

Stage 8M 给共享进程信号状态增加每个信号的 target TID：线程定向信号只由目标
任务消费，发送线程自己的 syscall 返回路径不会先取走它。

## per-signal target

[`syscall_host.h`](../vendor/avatar-next/include/syscall_host.h) 的
`struct syscall_host_signal_state` 增加：

```c
uint64_t pending_tid[SYSCALL_LAB_NSIG];  /* 0=进程定向，否则目标 task id */
```

- host `tkill`/`tgkill` 路径（`tid != 0`）通过 `user_find_by_tid()` 查找目标；
  - 先查进程主 tid（process pid），再查 4 个 thread slot 的 kt task id；
  - tgkill 仍校验 pid/tgid；
  - 设置 pending bit 和 `pending_tid[sig-1]=tid`；
- `kill` 进程定向路径把 `pending_tid` 清 0（任意线程可消费）；
- fork 复制 signal state 时清 pending_tid；exec 清空旧线程 target；
- host `user_signal_pending_interrupt()` 只把当前 task id 匹配的 pending signal
  视为可中断信号；
- 库 `deliver_pending_signals()` 在选择 unblocked signal 时跳过目标不匹配的
  pending bit；投递后清 pending bit 和 target；
- 发送线程的 syscall 返回路径会检查 target，因此不会再提前消费线程定向信号。

## 用户测试

```text
安装 SIGUSR1 handler（无 SA_RESTART）
pipe2()
target_tid = gettid()          # 主线程
fork/clone thread:
  worker: nanosleep 5ms -> tkill(target_tid, SIGUSR1) -> done=1
main: read(empty pipe) == -EINTR
      handler marker == SIGUSR1
      target_done == 1
close(pipe)
```

worker 的 tkill syscall 返回时，pending target 是主线程，worker 的
`deliver_pending_signals` 跳过该 bit；主线程阻塞 read 看到 target 匹配，返回
-EINTR，随后在 syscall 返回路径投递 handler。

关键输出：

```text
kt-demo: thread-directed signal PASS
```

SMP=1/4/8 通过；独立 fake host smoke 仍为 179 项，审计仍为 0 missing/0
disabled-module dependencies。

## 边界与后续

- `pending_tid` 每信号只有一个 target；同一信号同时发给多个线程时后写覆盖；
- blocked/saved_blocked 仍是进程级共享，没有 per-thread signal mask；
- `sigpending` 仍返回进程共享的 pending，不是按线程查询；
- 没有 siginfo/SA_SIGINFO、sigaltstack/sigsuspend/进程组；
- 4 个 thread slot 的上限仍存在；线程最终由测试宿主 join；
- Stage 8N 已补 per-thread signal mask，Stage 9F/9G/9H 已补 MSG_TRUNC、
  SCM_RIGHTS；下一步：线程组 exit_group/自动回收和真实网络评估。
