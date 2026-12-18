# Stage 9D：sendmsg / recvmsg 与 setsockopt

Stage 9D 实现 `sendmsg`/`recvmsg` 的 iovec 聚合与分散，并加入基础
setsockopt/getsockopt。

## sendmsg / recvmsg

[`syscall_host_net.c`](../vendor/avatar-next/kernel/linux/syscall_host_net.c)：

- 定义 x86_64 ABI `struct hostnet_msghdr`（56B）和 `hostnet_iovec`（16B）；
- sendmsg：
  - 复制 msghdr、最多 8 个 iovec 和可选的 msg_name；
  - 按 iovec 顺序聚集最多 1024B 到内核 buffer，再调用 host sendto；
  - 超过 1024B 的数据按流式部分发送（UDP 由宿主再按 256B 限制返回
    EMSGSIZE）；
  - 带有非空 msg_control 返回 ENOSYS（SCM_RIGHTS 未实现）；
- recvmsg：
  - 从 host recvfrom 接收最多 1024B 到内核 buffer；
  - 按 iovec 分散到用户 buffer，回写 msg_name/msg_namelen；
  - msg_controllen 清零，msg_flags 清零；
  - 同样拒绝非空 control；
- 使用已有 host `sendto`/`recvfrom`，不新增 host ops；TCP 忽略 name，UDP 用
  name 指向目标/返回来源。

## setsockopt / getsockopt

[`host/host_fs.c`](../host/host_fs.c)：

- SOL_SOCKET setsockopt 支持：
  - SO_REUSEADDR、SO_REUSEPORT、SO_KEEPALIVE、SO_BROADCAST（保存 int 状态）；
  - SO_SNDBUF、SO_RCVBUF（保存 buffer 值）；
  - SO_LINGER/SO_RCVTIMEO/SO_SNDTIMEO 接收并返回成功（不改变行为）；
- getsockopt 支持：
  - SO_TYPE、SO_DOMAIN、SO_PROTOCOL、SO_ERROR；
  - 上述布尔 option 和 SNDBUF/RCVBUF；
  - 不支持的 option 返回 ENOPROTOOPT；
- 这些状态目前只保存/查询，不改变 connect 冲突、缓冲区实际大小或超时行为。

## 用户测试

在已建立的 AF_INET loopback TCP 连接上：

```text
sendmsg(client, iov={"hel","lo"}) == 5
recvmsg(accepted, iov={"???","??"}) == 5，得到 "hello"
setsockopt(client, SOL_SOCKET, SO_REUSEADDR, 1) -> 0
getsockopt(client, SOL_SOCKET, SO_REUSEADDR) == 1
getsockopt(client, SOL_SOCKET, SO_TYPE) == SOCK_STREAM
setsockopt(client, SOL_SOCKET, SO_RCVBUF, 8192) -> 0
getsockopt(client, SOL_SOCKET, SO_RCVBUF) == 8192
```

关键输出：

```text
kt-demo: sendmsg/recvmsg/setsockopt PASS
```

SMP=1/4/8 通过；独立 fake host smoke 仍为 179 项，审计仍为 0 missing/0
disabled-module dependencies。

## 边界与后续

- msg_control/SCM_RIGHTS 未实现；带 control 的 sendmsg/recvmsg 返回 ENOSYS；
- 没有 MSG_PEEK/MSG_TRUNC/MSG_OOB/MSG_WAITALL 等 msg_flags 语义；
- iovec 上限 8，sendmsg/recvmsg 单次最多 1024B；
- setsockopt 的状态不参与实际行为；没有 SO_REUSEADDR 端口复用、TCP_NODELAY、
  SO_RCVLOWAT、SO_SNDBUF 实际流控等；
- TCP 仍不是完整协议栈（无握手窗口/重传/RST/TIME_WAIT），UDP 仍只有本机
  loopback；
- Stage 9E 已补 connected UDP 和 MSG_PEEK；下一步继续 Stage 9F 的 SCM_RIGHTS/
  msg_flags 或真实网络评估，并补齐 Stage 8 线程组生命周期、futex 扩展、
  SA_RESTART 和 rlimit/umask 强制执行。
