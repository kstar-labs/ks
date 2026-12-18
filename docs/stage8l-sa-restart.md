# Stage 8L：SA_RESTART 系统调用重启

Stage 8L 在 SA_RESTART 信号动作下，把被信号中断的 syscall 在用户 handler
返回后重新执行，而不是向调用者返回 `-EINTR`。

## 重启信息

[`syscall_host.h`](../vendor/avatar-next/include/syscall_host.h) 增加
`SYSCALL_LAB_SA_RESTART=0x10000000`，并在 signal state 中增加库维护字段：

```c
uint64_t restart_syscall_nr;  /* 用户 ABI 系统调用号 */
uint64_t restart_rip;         /* 被打断 syscall 指令地址 */
```

[`syscall.c`](../vendor/avatar-next/kernel/linux/syscall.c) 在 syscall 入口、
x86_translate 之前记录：

- `restart_syscall_nr = syscall_abi_nr(frame)`；
- `restart_rip = frame->rip - 2`（x86_64 syscall 指令长度为 2）。

该记录仅在 `ARCH_X86_64 && !NATIVE_TASK` host 模式启用。

## handler 前保存的可恢复帧

[`syscall_host_core.c`](../vendor/avatar-next/kernel/linux/syscall_host_core.c)
的 `deliver_pending_signals()` 在构造用户 sigframe 时先复制当前 trap frame
为 `saved`：

- 如果 action 带 `SA_RESTART`、当前返回值是 `-EINTR` 且 `restart_rip` 非零：
  - `saved.rip = restart_rip`；
  - `saved.rax = restart_syscall_nr`；
- 之后按原逻辑把 `saved` 放到用户栈、设置 handler frame，并把 live frame
  改成进入用户 handler。

用户 handler 返回后，`rt_sigreturn` 恢复 saved frame，CPU 回到原 syscall 指令，
使用原参数和原系统调用号再次执行。因为信号 pending 已在投递时清除，重启后的
阻塞 syscall 会继续等待。

## 用户测试

在 EINTR 测试之后安装带 `SA_RESTART` 的 SIGUSR1 handler：

```text
SIGUSR1 action: user_signal_handler + user_sigreturn + SA_RESTART
pipe2()
fork()
child: sleep 5ms -> kill(parent,SIGUSR1) -> sleep 5ms -> write(pipe,0x42)
parent: read(empty pipe)
        -> handler 被调用，marker==SIGUSR1
        -> syscall 自动重启
        -> child 写入后 read 返回 1
        -> byte==0x42
        -> wait4(child)
```

关键输出：

```text
kt-demo: SA_RESTART PASS
```

SMP=1/4/8 通过；独立 fake host smoke 仍为 179 项，审计仍为 0 missing/0
disabled-module dependencies。

## 边界与后续

- 只实现 x86_64 的 `rip-2` 还原（syscall 指令固定 2B）；其他架构未实现；
- 任何返回 `-EINTR` 的 host 阻塞 syscall 都按 SA_RESTART 重启，没有按
  syscall 类型区分 Linux 的可重启集合；
- 重启信息保存在进程共享 signal state，多线程同时阻塞时可能被另一线程的
  syscall 入口覆盖；
- 重启会从 syscall 入口重新执行整个调用；nanosleep 等不会保留剩余时间，
  futex 也会重新检查；
- 没有实现 `SA_RESTART` 之外的自动重启策略，也没有处理 `ERESTARTNOHAND` 等
  内核内部 restart 码；
- Stage 8M 已补线程定向 pending_tid；下一步：per-thread mask/线程组、其他
  rlimit；Stage 9F SCM_RIGHTS/MSG_TRUNC/真实网络。
