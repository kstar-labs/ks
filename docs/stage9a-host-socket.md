# Stage 9A：host network port 与 AF_UNIX socketpair

Stage 9A 开始接入网络：新增独立于 task/file 操作的 host network port，并使能
Linux socket syscall 前端。当前实现范围是 AF_UNIX + SOCK_STREAM 的
socketpair/socket fd、read/write、sendto/recvfrom、poll、shutdown、close；
AF_INET 及 bind/listen/accept/connect 等留待后续。

## feature gates

`syscall_lab_config.h` 新增 `SYSCALL_LAB_ENABLE_NATIVE_NET`，默认 0：

- `NET=0`：socket 系列 syscall 不编译；
- `NET=1, NATIVE_NET=0`：走 `syscall_host_net.c` 的 host network port；
- `NET=1, NATIVE_NET=1`：保留原 avatar-next ksocket/VFS socket 实现；
- `NATIVE_NET=1` 要求 `NET=1` 且 `NATIVE_TASK=1`。

kt-demo 现在定义 `SYSCALL_LAB_ENABLE_NET=1`，不定义 native net。

## host network port

[`syscall_host.h`](../vendor/avatar-next/include/syscall_host.h) 新增
`struct syscall_host_net_ops`：

```c
int (*socket)(int domain, int type, int protocol);
int (*socketpair)(int domain, int type, int protocol, int fds[2]);
int (*bind)(int fd, const void *addr, uint32_t len);
int (*listen)(int fd, int backlog);
int (*accept)(int fd, void *addr, uint32_t *len, int flags);
int (*connect)(int fd, const void *addr, uint32_t len);
int (*sendto)(int fd, const void *buf, uint64_t len, int flags,
              const void *addr, uint32_t addrlen);
int (*recvfrom)(int fd, void *buf, uint64_t len, int flags,
                void *addr, uint32_t *addrlen);
int (*shutdown)(int fd, int how);
int (*getsockname)(int fd, void *addr, uint32_t *len);
int (*getpeername)(int fd, void *addr, uint32_t *len);
int (*setsockopt)(int fd, int level, int optname, const void *optval,
                  uint32_t optlen);
int (*getsockopt)(int fd, int level, int optname, void *optval,
                  uint32_t *optlen);
};
```

宿主地址和 data 指针都指向库准备好的**内核 buffer**；用户指针由库负责
copy_from/to_user_bytes。`syscall_lab_set_net_ops()` 注册实现。

## 库侧

新增
[`syscall_host_net.c`](../vendor/avatar-next/kernel/linux/syscall_host_net.c)
和 `syscall_host_net.h`：

- socket：调用 host `socket`；
- socketpair：先把零数组写入用户 `sv` 以验证可写，再由 host 分配 fds，成功
  后复制 fds 到用户；
- sendto/recvfrom：最多复制 1024 字节 data 和 128 字节 sockaddr；host 读写的
  是库内核 buffer；
- bind/listen/accept/accept4/connect、getsockname/getpeername、
  setsockopt/getsockopt、shutdown 均经统一前端复制 ABI 参数；
- sendmsg/recvmsg 暂时返回 `-ENOSYS`；
- `addr == NULL` 的 accept/recvfrom 不要求 addrlen 指针。

`syscall.c` 的 net 分支现在按 `NATIVE_NET` 选择原来的 native handler 或上述
hostnet handler。用户 `socket(AF_INET,...)` 在 host 模式下返回
`-EAFNOSUPPORT`（原 ENOSYS 探针同步更新）。

## kt-demo 宿主

[`host/host_fs.c`](../host/host_fs.c)：

- 新增 `HOST_FS_FD_SOCKET` fd kind 和 `g_sockets[8]`；
- 每个 endpoint 有 256 字节单向 ring、peer 索引、refs、read/write shutdown
  标志；
- socketpair 创建两个互相连接的 endpoint 并分配两个 fd；
- socket() 创建一个未连接的 AF_UNIX endpoint；
- read/write 走同一 endpoint 收发，阻塞时使用 `hostfs_sleep_ms(1)`，
  O_NONBLOCK 返回 `-EAGAIN`；
- sendto/recvfrom 走 host network ops；socketpair 忽略发送地址，recvfrom 可
  返回 AF_UNIX family/len=2；
- poll 支持 POLLIN/POLLOUT/POLLHUP/POLLERR；epoll 通过 poll_fd 自动支持；
- shutdown(SHUT_RD/SHUT_WR/SHUT_RDWR) 设置 endpoint 标志，peer 随后看到 EOF
  或 EPIPE；
- fd close/dup/fork copy 都会维护 socket refs；fstat 返回 S_IFSOCK，
  lseek 返回 ESPIPE；
- bind/listen/accept/connect、setsockopt/getsockopt 返回 `-ENOSYS`；
  不支持的 domain/type 返回 EAFNOSUPPORT/ENOTSUP。

## 用户测试

`demo_user.c` 新增 `sys_socketpair`(53)、`sys_sendto`(44)、
`sys_recvfrom`(45)、`sys_shutdown`(48) 包装：

```text
socket(AF_UNIX, SOCK_STREAM) >= 0 -> close
socketpair(AF_UNIX, SOCK_STREAM) -> sv[2]
write(sv[0],"abc") -> read(sv[1]) == "abc"
poll(sv[1], POLLIN, 0) == 0
sendto(sv[0],"def") -> poll == 1/POLLIN -> recvfrom(sv[1]) == "def"
shutdown(sv[0], SHUT_WR) -> read(sv[1]) == 0
close(sv[0]); close(sv[1])
```

关键输出：

```text
kt-demo: AF_UNIX socketpair PASS
```

SMP=1/4/8 通过；独立 fake host smoke 仍为 179 项，审计为 0 missing/0
disabled-module dependencies。

## 边界与后续

- 只支持 AF_UNIX SOCK_STREAM 和 socketpair/socket；没有 AF_INET/AF_INET6；
- bind/listen/accept/connect 仍未实现，socketpair 是唯一连接建立方式；
- 没有 UDP/datagram 边界、没有 sendmsg/recvmsg、没有 SCM_RIGHTS/fd 传递；
- setsockopt/getsockopt 未实现；SO_REUSEADDR、SO_RCVBUF、SO_SNDBUF 等不支持；
- Stage 8J 已补阻塞 send/recv 的 EINTR；超时/非阻塞只依赖 fd O_NONBLOCK 或
  MSG_DONTWAIT；
- 没有真实网卡、IP/TCP/UDP 协议栈或 lwIP；socket fd 的地址均按未命名 AF_UNIX
  返回；
- Stage 9B 已在该 socket/endpoint 模型上加入 AF_INET 127.0.0.1 loopback TCP
  的 bind/listen/accept/connect；下一步推进 UDP、sendmsg/recvmsg 和 socket
  options。
