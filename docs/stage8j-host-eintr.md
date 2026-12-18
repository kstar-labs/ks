# Stage 8J：阻塞 I/O、futex 与信号的 EINTR

Stage 8J 把 host signal 和阻塞系统调用接起来：宿主阻塞点检测到未阻塞 pending
signal 时返回 `-EINTR`；库在 syscall 返回路径先保留 `-EINTR`，随后投递信号。
用户 handler 经 restorer/rt_sigreturn 返回后，原阻塞调用看到 `-EINTR`。

## 信号中断判定

[`host/include/host_fs.h`](../host/include/host_fs.h) 暴露
`user_signal_pending_interrupt()`，由 [`host/user_mode.c`](../host/user_mode.c)
实现：

- 看当前进程/线程组共享的 `signals.pending & ~signals.blocked`；
- SIG_IGN 忽略；
- SIG_DFL 且属于默认忽略集合（SIGCHLD/SIGCONT/SIGURG/SIGWINCH/SIGTTIN/
  SIGTTOU/SIGTSTP）忽略；
- 其他未阻塞 pending signal 返回 true。

该 helper 只做中断判定，不消费信号；真正投递仍由库在 syscall 返回路径完成。

## 阻塞点

[`host/host_fs.c`](../host/host_fs.c)：

- pipe read/write、eventfd read/write、socket endpoint send/recv 的
  `hostfs_sleep_ms(1)` 循环在睡眠前检查 pending signal，返回 `-EINTR`；
- poll/select 循环、epoll_pwait（传播 hostfs_poll 错误）和 AF_INET accept
  等待同样检查；
- socket/pipe/eventfd 的 O_NONBLOCK `EAGAIN` 优先于 EINTR 检查；
- host_fs.c 定义 `HOST_FS_E_INTR=4`，映射到库 errno EINTR。

[`host/user_mode.c`](../host/user_mode.c)：

- `host_sleep_until_ns()` 改成 1ms chunk 的 sleeping loop，每段前检查 pending；
  被信号中断返回 `-EINTR`；
- `host_wait_child()` 阻塞等待 child exit 时每 1ms 检查 signal，信号返回
  `-EINTR` 而不消费 child；
- `host_send_signal()` 更新 pending 后 `kt_wait_queue_signal_all()` 唤醒
  futex waiter；
- host futex waiter 增加 `interrupted` 字段，condition 在 lock 下检查
  pending signal；被信号中断的 FUTEX_WAIT 返回 `-EINTR`；
- `host_futex_wait()` 进入等待前也检查 pending，避免已挂起信号漏检。

库侧信号投递仍在 `syscall.c` 的 syscall 返回路径执行：host handler 返回
`-EINTR`，`syscall_abi_set_ret()` 保存返回值，`deliver_pending_signals()` 构造
handler frame；用户 handler 返回后 rt_sigreturn 恢复原帧，阻塞 syscall 得到
`-EINTR`。

## 用户测试

1. blocking read EINTR：

```text
pipe2()
fork()
child: nanosleep 5ms -> kill(parent,SIGUSR1) -> exit
parent: read(empty pipe) == -EINTR
        signal handler marker == SIGUSR1
        wait4(child) == child
```

2. futex EINTR：

```text
futex_word = 0
fork()
child: nanosleep 5ms -> kill(parent,SIGUSR1) -> exit
parent: futex_wait(word, expected=0) == -EINTR
        signal handler marker == SIGUSR1
        wait4(child) == child
```

关键输出：

```text
kt-demo: blocking read EINTR PASS
kt-demo: futex EINTR PASS
```

SMP=1/4/8 通过；独立 fake host smoke 仍为 179 项，审计仍为 0 missing/0
disabled-module dependencies。

## 边界与后续

- 没有 SA_RESTART、自动重启和剩余时间回填；nanosleep/clock_nanosleep 被中断时
  只返回 EINTR，不写 rem；
- signal pending/mask 仍是进程级，没有 per-thread signal mask；同进程线程发送
  的信号可能由发送线程自己的 syscall 返回路径投递；
- futex EINTR 通过全局唤醒后由 waiter 检查 pending 实现；一个 signal 会唤醒
  wait queue 上全部 waiter；
- EINTR 覆盖 pipe/socket/eventfd/poll/epoll/accept/futex/sleep/wait 等 host
  helper，但测试只显式覆盖 pipe read 和 futex wait；
- 没有信号打断后的内核对象状态回滚（目前阻塞点均未消费资源）；
- Stage 9C 已补 UDP loopback datagram；下一步：Stage 9D（sendmsg/recvmsg/
  setsockopt）和 Stage 8 线程组生命周期/futex 扩展。
