# Stage 8D：host fork 与 wait/进程继承

Stage 8D 把 host task port 扩成可用于进程生命周期的边界：`clone_current` 和
`wait_child`。当前实现的是 **fork 语义**（独立地址空间、独立 fd 表），不是
`CLONE_VM` 线程；`fork`/`vfork` 经 syscall 号转换后都落在该路径。

## host task port

[`syscall_host.h`](../vendor/avatar-next/include/syscall_host.h) 新增：

```c
int (*clone_current)(uint64_t flags, void *frame);
int (*wait_child)(int pid, int options, int *exit_code,
                  uint64_t *utime_ns, uint64_t *stime_ns);
```

[`syscall_host_task.c`](../vendor/avatar-next/kernel/linux/syscall_host_task.c)
提供 `syscall_lab_clone_current()` / `syscall_lab_wait_child()`；未注册时返回
`-ENOSYS`。

## 库侧

- 配置中的 `PROC_CREATE` 在 host 模式不再要求 native task/mm；native 模式仍
  要求 `NATIVE_TASK + MM`。kt-demo 以 `-DSYSCALL_LAB_ENABLE_PROC_CREATE=1`
  构建库；
- `syscall.c` 的 `clone` case 在 host 模式调用 `host_clone_handler()`；
- `syscall_host_core.c`：
  - `host_clone_handler()` 把 flags 和 trap frame 交给宿主，父进程返回子 PID；
  - `wait_handler()` 调用 host `wait_child`，把原始退出码编码成 Linux wait
    status（`exit_code << 8`），并复制 18 个 u64 的 rusage（utime/stime 纳秒
    转秒/微秒，其余为零）；
  - `waitid` 仍为 `-ENOSYS`；
- `PROC_CREATE` 默认仍为 0；独立 fake host 构建不受影响。

## kt-demo 宿主

[`host/user_mode.c`](../host/user_mode.c)：

- 每个用户进程新增 pid/parent_pid、子进程状态和 fork frame；
- host `clone_current`：
  - 只接受低 8 位 exit-signal（当前 fork 路径 flags=17）；`CLONE_VM`、
    `CLONE_THREAD`、`CLONE_FILES` 等返回 `-ENOSYS`；
  - 复制地址空间：逐页分配新数据页、复制内容、复用原页表属性；当前无 COW；
  - 复制 fd 表/cwd：console、ramfs node、ext4 文件/目录、pipe、eventfd 通过
    `host_fs_clone()` 复制并递增对应全局引用计数；epoll fd 暂不支持 fork；
  - 复制 trap frame 并把子进程 `rax` 置 0；子进程通过新 task 的
    `arch_enter_user_frame()` 从 syscall 返回点恢复；
  - 子任务 pin 在 CPU0，使用 `kt_task_handle_id()` 取得 PID；
- host `wait_child`：
  - 支持阻塞等待和 `WNOHANG`（`kt_task_handle_has_exited()`）；
  - `wait4` 之后 join kt task，unmap/释放子进程地址空间和 fd 表，清空子进程
    槽位；
  - 当前每个父进程只跟踪一个子进程；`WUNTRACED`/`WCONTINUED` 被接受但不产生
    stop/continue 结果；子进程当前总是 normal exit，rusage CPU time 暂为 0；
- `getppid` 返回当前用户进程的 parent_pid；父子 PID 使用 kt task id。

## 测试

用户测试：

```text
pipe2
fork()
  子：getpid > 0、getppid==parent_pid、写继承的 pipe、修改全局 marker、
      打印后 nanosleep 10ms、exit(42)
  父：wait4(WNOHANG)==0；等待期间 child sleep
      wait4(blocking)==child；status==(42<<8)
      parent 的 marker 仍为 0（证明地址空间独立）
      从继承 pipe 读到 0x66（证明 fd/pipe 继承）
      close pipe
```

关键输出：

```text
kt-demo: fork child running
kt-demo: fork/wait4 PASS
```

SMP=1/4/8 通过；独立 fake host smoke 仍为 179 项，审计仍为 0 missing/0
disabled-module dependencies。

## 边界与后续

- 只支持 fork 语义，不支持线程/`CLONE_VM`、共享 fd 表；Stage 8D 时点不支持
  exec（Stage 8E 已补入 host execve）；
- 每个父进程只跟踪一个子进程（用户进程池为 2）；父进程不 wait 时子进程不会
  被自动回收；
- ramfs 文件的 open-file-description/共享 offset 未建模；ext4 句柄通过 dup
  共享；epoll fd 暂拒绝 fork；
- 子进程没有完整 exit-signal/stop/continue wait 状态，rusage CPU time 为 0；
- Stage 8E 已补入 host execve，Stage 8F 已补入 host signal，Stage 8G 已补入
  CLONE_VM 线程；下一步继续 Stage 8：futex、rlimit/times/umask/prctl。
