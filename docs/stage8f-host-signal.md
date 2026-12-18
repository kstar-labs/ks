# Stage 8F：host 信号投递与 rt_sigreturn

Stage 8F 给 host task port 增加每进程信号状态，并在 syscall 返回路径投递
pending 信号。当前接通 `rt_sigaction`、`rt_sigprocmask`、`rt_sigpending`、
`rt_sigreturn`、`kill`、`tkill`、`tgkill`；`sigaltstack`/`sigsuspend`/进程组
语义仍未实现。

## host task port

[`syscall_host.h`](../vendor/avatar-next/include/syscall_host.h) 新增：

```c
struct syscall_host_sigaction {
    uint64_t handler, flags, restorer, mask;
};

struct syscall_host_signal_state {
    struct syscall_host_sigaction actions[SYSCALL_LAB_NSIG];
    uint64_t pending;
    uint64_t blocked;
    uint64_t saved_blocked;
    uint64_t frame_sp;
};
```

以及 task ops：

```c
struct syscall_host_signal_state *(*signal_state)(void);
int (*send_signal)(int pid, int tid, int sig);
```

`syscall_lab_signal_state()` / `syscall_lab_send_signal()` 包装未注册时返回
`NULL` / `-ENOSYS`。

## 库侧

[`syscall_host_core.c`](../vendor/avatar-next/kernel/linux/syscall_host_core.c)：

- `rt_sigaction`：
  - 校验 sigsetsize=8、sig 范围及 SIGKILL/SIGSTOP；
  - 复制 32 字节内核 ABI sigaction（handler/flags/restorer/mask）；
  - 写入 host signal state，并按需返回旧 action；
- `rt_sigprocmask`：复制/写回 8 字节掩码，屏蔽 SIGKILL/SIGSTOP，支持
  SIG_BLOCK/SIG_UNBLOCK/SIG_SETMASK；
- `rt_sigpending`：返回 `pending & blocked`；
- `rt_sigreturn`：从 host state 的 `frame_sp` 读回用户栈上的 trap frame，
  恢复 blocked mask，清除 frame_sp；
- `kill`/`tkill`/`tgkill`：校验信号号后调用 host `send_signal`；
- `deliver_pending_signals`（由 syscall 返回路径在 host 模式调用）：
  - 选择最低编号的 `pending & ~blocked` 信号；
  - SIG_IGN 直接忽略；SIG_DFL 对默认忽略集合忽略，其余调用 host
    exit(128+sig)；
  - 用户 handler 在用户栈上保存 trap frame 和 restorer 返回地址，设置
    handler/rdi=sig、清除方向标志，并屏蔽当前信号及 sa_mask；
  - 栈写入失败时回滚 pending/blocked；
  - 当前仅 x86_64 实现帧构建，且 restorer 使用用户提供的 sa_restorer（宿主的
    sigret_page 为 0 时会回滚投递）；
- `syscall.c` 在 host 模式、`syscall_abi_set_ret` 之后调用
  `deliver_pending_signals(NULL, frame)`。

## kt-demo 宿主

[`host/user_mode.c`](../host/user_mode.c)：

- `struct user_mode_process` 增加 `syscall_host_signal_state signals`；
- `host_signal_state()` 返回当前用户进程的信号状态；
- `host_send_signal`：
  - `tid==0` 时按 kill 语义支持 pid>0 / pid==0（当前进程）/ pid==-1（所有
    用户进程）；pid<-1 返回 ESRCH；
  - `tid!=0` 时按线程查找；当前每进程一个用户线程，pid>0 时校验 tgid；
  - sig==0 只检查目标存在；
- fork 复制父进程 signal actions/blocked，但清除 pending/saved_blocked/frame_sp；
- exec 把 signal actions 重置为 SIG_DFL（pending/blocked 暂时保留），并清除
  frame_sp/saved_blocked。

## 用户 ABI 与测试

用户态使用 32 字节 kernel sigaction 布局：

```c
struct user_sigaction {
    u64 sa_handler, sa_flags, sa_restorer, sa_mask;
};
```

测试安装 SIGUSR1 handler 和用户态 restorer（`mov $15,%rax; syscall`）：

```text
rt_sigaction(SIGUSR1, handler, SA_RESTORER, restorer, sigsetsize=8)
kill(getpid(), SIGUSR1)
  syscall 返回前投递信号，handler 设置 signal_marker=10
  用户 restorer 执行 rt_sigreturn，恢复 kill 的返回帧
kill 返回后 marker == 10

rt_sigprocmask(SIG_BLOCK, SIGUSR1)
kill(getpid(), SIGUSR1)
  marker 仍为 0；rt_sigpending 返回 SIGUSR1 位
rt_sigprocmask(SIG_UNBLOCK, SIGUSR1)
  syscall 返回前投递，handler 设置 marker=10
```

关键输出：

```text
kt-demo: signal PASS
```

SMP=1/4/8 通过；独立 fake host smoke 仍为 179 项，审计仍为 0 missing/0
disabled-module dependencies。

## 边界与后续

- 只在 syscall 返回路径投递；用户态自旋或阻塞在 wait/sleep/poll 中的任务不会被
  新信号立即唤醒，也还没有 EINTR/remaining 回填；Stage 8J 已让阻塞 I/O/
  futex 返回 EINTR，但仍无 SA_RESTART 和 remaining 回填；
- host state 只有一个 `frame_sp`，用户 handler 执行期间不投递新信号（等
  sigreturn 后再投递），不支持嵌套 handler；
- 没有 `sigaltstack`/`sigsuspend`/`sigwait`、SA_SIGINFO、SA_NODEFER、SA_RESTART
  等完整语义，也没有进程组/会话；
- 默认终止通过 host exit(128+sig) 走正常退出，wait status 不报告 exit-signal；
- fork/exec 的完整信号语义（exec 对 ignored 的处理、pending 清除策略等）仍是
  简化版；
- Stage 8G 已补入 CLONE_VM 线程，Stage 8H 已补入基本 futex，Stage 8I 已补入
  rlimit/umask/prctl/times，Stage 9A 已开始 host network port；下一步继续
  Stage 8 的 EINTR/阻塞唤醒/线程组/futex 扩展。
