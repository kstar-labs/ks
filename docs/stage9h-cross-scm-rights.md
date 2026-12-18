# Stage 9H：跨进程 SCM_RIGHTS fd 传递

Stage 9H 扩展 Stage 9G 的 SCM_RIGHTS：fd 消息保留发送者 fd 表引用，接收端在
自己的 fd 表创建副本，因此 fork 后的父子进程可通过 socketpair 传递 fd。

## 跨 fd 表复制

[`host/host_fs.c`](../host/host_fs.c)：

- 将 `hostfs_dup_into()` 重构成 `hostfs_dup_between(src, oldfd, dst, newfd,
  cloexec)`；
  - 统一处理 ext4/ext4_dir/pipe/eventfd/epoll/socket 的底层对象引用递增；
  - `hostfs_dup_into()` 保持为同 fs 包装；
- fdmsg 仍保存发送时在当前 fs 复制的 fd 号和 `owner_fs`；
- recv_fds 收到 fdmsg 时：
  - 通过 `user_mode_fs_is_live(owner_fs)` 检查发送进程 fd 表仍存活；
  - 为每个 fd 在**接收端 fs**分配新 fd，并 `hostfs_dup_between()` 复制对象；
  - 复制完成后释放发送端 fdmsg 里的旧 fd；
  - 如果发送进程已被 reaped，返回 ENOSYS；
- 同进程和跨进程走同一路径（跨进程时 `owner_fs != 当前 fs`）。

[`host/user_mode.c`](../host/user_mode.c) 增加 `user_mode_fs_is_live()`，按
user_mode_process 槽位检查对应 host_fs 是否仍属于活动进程。

## 用户测试

```text
parent: socketpair() / pipe2() / fork()
child:  sendmsg(sv[0], "y", SCM_RIGHTS(pipe_read)) -> exit
parent: recvmsg(sv[1]) -> "y", passed_fd
        close(parent pipe_read)
        write(pipe_write,"w")
        read(passed_fd) == "w"
        wait4(child)
```

child 退出但尚未被 wait4 reaped，其 fd 表仍存活；parent 的 recv_fds 从 child
fd 表复制 pipe reader，随后 child 的 send-time duplicate 被释放。

关键输出：

```text
kt-demo: cross-process SCM_RIGHTS PASS
```

SMP=1/4/8 通过；独立 fake host smoke 仍为 179 项，审计仍为 0 missing/0
disabled-module dependencies。

## 边界与后续

- 发送进程必须仍存活（未被 wait4 reaped）；没有独立的 file reference，未来
  应改为全局对象引用；
- 没有 SCM_CREDENTIALS、多 cmsg、ancillary truncation；
- 只为 stream socket 实现，最多 4 个 fd、队列深度 4；
- fd 号在 send 时已在发送者 fs 分配、在 recv 时再复制到接收者 fs；
- 没有 msghdr 的组合 `msg_name`/多 cmsg 支持；
- Stage 8N 已补 per-thread signal mask，Stage 9I 已补 MSG_WAITALL；下一步：
  线程组生命周期或 mm COW；Stage 9J 可评估真实网络栈。
