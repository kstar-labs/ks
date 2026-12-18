# Stage 8G：CLONE_VM 线程与共享地址空间

Stage 8G 在 host clone 路径上加入最小线程语义：`clone(CLONE_VM|CLONE_FS|
CLONE_FILES|CLONE_SIGHAND|CLONE_THREAD)` 创建共享当前进程地址空间、fd 表、
signal state 的 kt 任务。线程使用调用者提供的新用户栈，从 clone 返回点
（rax=0）开始执行。

## host task port

`clone_current` 增加子栈参数：

```c
int (*clone_current)(uint64_t flags, uint64_t child_stack, void *frame);
```

`syscall_lab_clone_current()` 同步更新；库的 `host_clone_handler()` 把
`regs[1]`（clone 的 stack 参数）传给宿主。

## kt-demo 宿主

[`host/user_mode.c`](../host/user_mode.c)：

- 允许的线程 flags 为
  `CLONE_VM|CLONE_FS|CLONE_FILES|CLONE_SIGHAND|CLONE_THREAD`；其他 flag
  返回 `-ENOSYS`；线程必须提供非零 child_stack；
- `host_clone_thread()`：
  - 从最多 4 个 `user_thread_slot` 中分配槽位；
  - 线程 ext 指向父进程（共享 root/maps/fs/signals/heap）；
  - 子栈写入复制后的 trap frame，`rax=0`、`rsp=child_stack`；
  - 创建 kt 任务，入口 `user_thread_entry()`，pin 在 CPU0；
- `user_thread_entry()` 只设置 TSS/每 CPU syscall stack top 并
  `arch_enter_user_frame(&ext->start_frame)`，不修改 process->pid；
- `host_current_pid()` 在用户任务上返回所属 process 的 pid，`getpid()` 对
  worker thread 返回线程组 pid；`gettid()` 仍返回 kt task id；
- `user_reap_threads()`：主任务结束后由测试宿主 join 进程关联的线程任务；
  这是当前 kt 测试宿主的清理路径，不是 Linux 线程等待 ABI；
- fork 仍走独立地址空间路径；线程调用 execve 返回 `-ENOSYS`（共享 VM 下
  替换整个进程映像需要线程组整体处理）；线程 fork/wait 子进程尚未验证。

## 用户侧 trampoline

[`user/demo_user.c`](../user/demo_user.c) 内嵌一个最小 x86_64
`user_clone_thread()`：

- 把 child function 指针放 r9、参数放 r8；
- 执行 clone(56)：`rdi=flags, rsi=stack, rdx=0, r10=0`（r8 仅为保留参数）；
- 子进程返回 rax=0 时切换到新栈，`call *%r9` 调 worker；
- worker 返回后组装 `exit(60)` 退出线程；父进程 ret 返回子 tid。

测试创建两个线程，worker 检查 `getpid()==主进程 pid` 且
`gettid()!=主进程 pid`，写共享全局 `thread_done[]`；主线程循环
`sched_yield` 等待两者完成，再检查共享标志和 `thread_fail`。

关键输出：

```text
kt-demo: clone thread PASS
```

SMP=1/4/8 通过；独立 fake host smoke 仍为 179 项，审计仍为 0 missing/0
disabled-module dependencies。

## 边界与后续

- 线程组生命周期仍不完整：`exit_group` 只退出调用线程，主线程退出后由测试
  宿主 join 其余线程；没有 pthread/thread join Linux ABI；
- 没有 CLONE_SETTLS/CLONE_PARENT_SETTID/CLONE_CHILD_CLEARTID/CLONE_SYSVSEM；
  FS base 按进程共享而不是按线程；
- signal state 为进程共享，尚无线程定向 pending/tkill 查询；信号仍只在
  syscall 返回路径投递；
- Stage 8H 已在该线程模型上补入基本 futex WAIT/WAKE，Stage 8I 已补入
  rlimit/umask/prctl/times 基础策略；bitset/requeue/PI/robust 和 EINTR 仍未
  实现；
- `exit_group`、线程自动回收和线程栈的进程级清理需在后续完善。
