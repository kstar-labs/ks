# Stage 8N：per-thread signal mask

Stage 8N 把 signal blocked mask 从进程共享改为 per-task：每个主线程/worker
线程有自己的 blocked 和 saved mask，信号 disposition、pending 和 pending target
仍按进程共享。

## host task port

task ops 增加：

```c
uint64_t (*signal_mask_get)(void);
void (*signal_mask_set)(uint64_t mask);
uint64_t (*signal_saved_mask_get)(void);
void (*signal_saved_mask_set)(uint64_t mask);
```

[`host/user_mode.c`](../host/user_mode.c)：

- `user_mode_ext` 增加 `signal_mask`、`signal_saved_mask`；
- fork child 继承当前线程 mask；CLONE_VM 线程继承创建者 mask；
- `user_signal_pending_interrupt()` 使用当前 task 的 mask 判定中断；
- USER_MAX_THREADS 从 4 增加到 8（容纳后续线程测试）。

## 库侧

[`syscall_host_core.c`](../vendor/avatar-next/kernel/linux/syscall_host_core.c)：

- `rt_sigprocmask` 读写当前离线 task mask；
- `rt_sigpending` 返回 `pending & current_mask`，并过滤 target 不是当前 task 的
  pending bit；
- `deliver_pending_signals`：
  - unblocked = pending & ~current_mask；
  - 投递时把 current mask 保存到 task saved mask；
  - 新 mask = current_mask | signal bit | sa_mask；
  - 失败恢复 current mask；
- `rt_sigreturn` 恢复 task saved mask；
- 旧 `state->blocked`/`state->saved_blocked` 字段保留但不再作为运行状态。

## 用户测试

```text
安装 SIGUSR1 handler（无 SA_RESTART）
sigprocmask(SIG_BLOCK, SIGUSR1)        # 仅主线程
clone worker：
  worker 继承 blocked mask
  worker sigprocmask(SIG_UNBLOCK, SIGUSR1)   # 仅 worker
  worker tkill(self, SIGUSR1)
  -> worker 的 syscall 返回路径投递 handler，marker=SIGUSR1
  worker done=1
main: 等 worker done，检查 marker
      sigprocmask(SIG_UNBLOCK, SIGUSR1)
```

关键输出：

```text
kt-demo: per-thread signal mask PASS
```

SMP=1/4/8 通过；独立 fake host smoke 仍为 179 项，审计仍为 0 missing/0
disabled-module dependencies。

## 边界与后续

- signal actions、pending 和 pending_tid 仍是进程共享；
- `frame_sp` 仍是进程共享：一个线程处于信号 handler 时其他线程的新信号会延迟；
- 没有 sigaltstack/sigsuspend/siginfo、进程组；
- 线程组 exit_group/自动回收仍未实现，线程最终由测试宿主 join；
- Stage 8O 已补 MAP_PRIVATE file-backed mmap；下一步：线程组生命周期、COW、
  Stage 9I 真实网络评估。
