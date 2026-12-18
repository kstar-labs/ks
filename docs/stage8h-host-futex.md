# Stage 8H：host futex WAIT / WAKE

Stage 8H 在 CLONE_VM 线程模型上接入基本 futex：库解析 Linux futex ABI 和
timeout，宿主用 kt wait queue 阻塞线程、按进程地址空间 + 用户地址匹配唤醒。

## host task port

[`syscall_host.h`](../vendor/avatar-next/include/syscall_host.h) 新增：

```c
int (*futex_wait)(uint64_t uaddr, uint32_t expected, uint64_t deadline_ns);
int (*futex_wake)(uint64_t uaddr, int count);
```

`syscall_lab_futex_wait()` / `syscall_lab_futex_wake()` 在未注册时返回
`-ENOSYS`。

## 库侧

[`syscall_host_core.c`](../vendor/avatar-next/kernel/linux/syscall_host_core.c)
的 `futex_handler()`：

- 屏蔽 `FUTEX_PRIVATE_FLAG` 和 `FUTEX_CLOCK_REALTIME`；
- `FUTEX_WAIT`：先尝试复制用户相对 timeout timespec，校验后转成绝对
  monotonic deadline（UINT64_MAX 表示无超时），调用 host `futex_wait`；
- `FUTEX_WAKE`：调用 host `futex_wake(uaddr, count)`；
- PI 操作 6/7/8 返回 `-ENOTSUP`，其余未知 op 返回 `-ENOSYS`；
- futex 用户值检查由宿主在 wait queue 锁下完成，避免 value 变化与入队之间
  丢唤醒。

## kt-demo 宿主

[`host/user_mode.c`](../host/user_mode.c)：

- 全局 `kt_wait_queue_t user_futex_wq`，启动时初始化；
- 最多 8 个 `user_futex_waiter`，key 为 `(user_mode_process*, uaddr)`，
  线程共享同一个进程对象，因此共享 futex；
- `host_futex_wait()`：
  - 先在当前用户地址空间读取 32-bit word，值不等于 expected 时返回
    `-EAGAIN`，坏指针返回 `-EFAULT`；
  - timeout 截止已过返回 `-ETIMEDOUT`；否则按 1 ms tick 向上取整得到
    wait queue timeout_ticks；
  - 分配 waiter，设置字段后在 FIFO 条件回调里再次读取用户值并设置
    `waiting`；调用 `kt_wait_queue_wait()` 阻塞；
  - 被唤醒返回 0，超时返回 `-ETIMEDOUT`，并通过
    `kt_wait_queue_update()` 在锁内释放 waiter 槽；
- `host_futex_wake()`：
  - 在 wait queue 锁下遍历 waiter，按 process+uaddr 匹配、最多标记 count 个
    `woken`，再 `kt_wait_queue_signal_all()` 唤醒全部等待者；
  - 返回实际匹配/唤醒的 waiter 数；count<=0 返回 0；
- 未匹配的等待者被唤醒后会重新检查条件并继续睡，属于简单唤醒策略；
- futex wait 目前不使用信号打断（未实现 EINTR）。

## 用户测试

`demo_user.c` 增加 `sys_futex(202)` 包装和 `futex_worker`：

```text
word=0
futex_wait(word, expected=1234) == -EAGAIN
futex_wake(word, 1) == 0

创建 futex worker：
  worker ready=1 -> futex_wait(word, expected=0) 阻塞
  主线程 sleep 2ms -> word=1 -> futex_wake(word,1) == 1
  worker 被唤醒，检查 word==1，done=1；主线程等待 done
word=0
futex_wait(word, expected=0, timeout=2ms) == -ETIMEDOUT
futex_wake(word,1) == 0
```

关键输出：

```text
kt-demo: futex wait/wake PASS
```

SMP=1/4/8 通过；独立 fake host smoke 仍为 179 项，审计仍为 0 missing/0
disabled-module dependencies。

## 边界与后续

- 只实现基本 FUTEX_WAIT/FUTEX_WAKE；没有 FUTEX_WAIT_BITSET/WAKE_BITSET、
  REQUEUE、CMP_REQUEUE、robust list、PI futex；
- Stage 8J 已补信号打断/EINTR；仍无 timeout 剩余时间；futex wait 期间其他线程发送的
  信号不会唤醒它，信号会在后续 syscall 返回路径处理；
- timeout 精度为 kt 1 ms tick；最多 8 个 waiter，等待队列为全局单队列；
- futex key 是进程对象 + VA；独立 fork 进程之间不共享 futex，线程共享；
- 没有死锁检测/优先级继承；
- Stage 8I 已补入 rlimit/umask/prctl/times；下一步继续 Stage 8：EINTR/阻塞
  唤醒、线程组生命周期和 futex 扩展，然后 Stage 9 网络。
