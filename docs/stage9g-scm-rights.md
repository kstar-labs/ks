# Stage 9G：SCM_RIGHTS fd 传递（同进程）

Stage 9G 在 sendmsg/recvmsg 上实现 SCM_RIGHTS 的基础 fd 传递：控制消息中的
fd 在发送时复制到接收端的 fd 表，接收端 recvmsg 得到新的 fd 号。

## host net ops

[`syscall_host.h`](../vendor/avatar-next/include/syscall_host.h) 增加：

```c
int (*send_fds)(int fd, const void *buf, uint64_t len, int flags,
                const int *fds, uint32_t nfds);
int (*recv_fds)(int fd, void *buf, uint64_t len, int flags,
                void *addr, uint32_t *addrlen,
                int *fds, uint32_t *nfds);
```

host `host_fs_socket` 增加 fdmsg queue（4 项，每项最多 4 个 fd），条目保存：

```c
struct host_fs *owner_fs;
int count;
int fds[4];
```

[`host/host_fs.c`](../host/host_fs.c)：

- `send_fds`：
  - 要求 connected stream socket；
  - 通过 `hostfs_dup()` 在当前进程 fd 表复制每个 fd，成功后再发送数据；
  - 把新 fd 号排到 peer endpoint 的 fdmsg queue；
  - 数据发送失败或队列满时回收已复制的 fd；
- `recv_fds`：
  - 先从 stream endpoint 接收数据；
  - 如果 receiver 队列有 fdmsg，返回其中的 fd 号（fd 已在当前进程 fd 表）；
  - 如果 owner_fs 不是当前 fs 返回 ENOSYS（当前只支持同进程传递）；
  - 可返回 peer sockaddr；
- fd 的 pipe/ext4/eventfd/socket 等引用计数仍由 `hostfs_dup()`/release 维护。

## 库侧

[`syscall_host_net.c`](../vendor/avatar-next/kernel/linux/syscall_host_net.c)：

- `hostnet_sendmsg_handler()` 解析控制 buffer 中的 cmsg：
  - `cmsg_len`、SOL_SOCKET、SCM_RIGHTS；
  - 最多 4 个 fd；
  - 带 SCM_RIGHTS 时调用 host send_fds，不走普通 sendto；
- `hostnet_recvmsg_handler()`：
  - 用户提供 control buffer 时调用 host recv_fds；
  - 收到 fd 后构造 `cmsghdr{cmsg_len, SOL_SOCKET, SCM_RIGHTS}` 和 fds；
  - `msg_controllen` 回写实际 cmsg 长度；
  - 无 fd 时最多写 0；
- 不支持多个 cmsg、SCM_CREDENTIALS、SCM_RIGHTS 与 msg_name 组合（返回 ENOSYS）。

## 用户测试

```text
socketpair(AF_UNIX, SOCK_STREAM)
pipe2()
sendmsg(sv[0], data="x", control=cmsg{len=20,SOL_SOCKET,SCM_RIGHTS}+pipe_read)
recvmsg(sv[1]) -> data "x", control cmsg len=20, level=SOL_SOCKET,type=SCM_RIGHTS
                 passed_fd = cmsg.fd
close(original pipe_read)
write(pipe_write,"z")
read(passed_fd) == "z"     # 原 fd 已关闭，新 fd 仍持有 pipe reader
close(passed_fd/pipe_write/socketpair)
```

关键输出：

```text
kt-demo: SCM_RIGHTS PASS
```

SMP=1/4/8 通过；独立 fake host smoke 仍为 179 项，审计仍为 0 missing/0
disabled-module dependencies。

## 边界与后续

- 只在同一用户进程（同一 host_fs）内支持 SCM_RIGHTS；跨 fork/进程传递返回
  ENOSYS；
- 最多 4 个 fd，fdmsg 队列 4；只为 stream socket 实现，UDP/SCM_RIGHTS 不支持；
- fd 在 send 时就已经在接收端 fd 表分配，而不是 recv 时；发送者关闭原 fd
  不影响已排队的引用；
- 没有 SCM_CREDENTIALS/多 cmsg/ancillary truncation 语义；
- Stage 9H 已扩展到跨进程 SCM_RIGHTS；下一步：Stage 8N per-thread signal
  mask/线程组，或 mm 文件映射/COW；Stage 9I 全面评估真实网络。
