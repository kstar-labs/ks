# Stage 9C：AF_INET UDP loopback datagram

Stage 9C 在 AF_INET socket 模型上加入 `SOCK_DGRAM`：bind 后通过 sendto/recvfrom
在本机 127.0.0.1 上按端口投递和接收带来源地址的数据报，并接入 poll。

## datagram 状态与队列

`host_fs_socket` 增加：

```c
uint8_t type;                          /* SOCK_STREAM / SOCK_DGRAM */
struct host_fs_dgram dgrams[4];
int dgram_count;
```

每个数据报保存 source port/address、长度和最多 256B data。队列深度 4；数据报
超过 256B 返回 EMSGSIZE，队列满返回 EAGAIN。

## socket / bind / 发送

- `socket(AF_INET, SOCK_DGRAM, 0)` 创建 UDP endpoint；AF_UNIX 仍只支持
  SOCK_STREAM；
- bind 与 TCP 共用 AF_INET loopback 端口分配/冲突检查；
- sendto 的 AF_INET 目标地址必须是 127.0.0.1 且端口非零；
- 发送者未 bind 时自动分配 ephemeral 端口；
- 在全局 socket pool 查找同端口、domain=AF_INET、type=SOCK_DGRAM 的接收端；
- 没有接收者返回 ECONNREFUSED；
- 数据报复制进 receiver 的 dgram queue，记录发送者本地地址/端口，返回发送长度；
- stream socket 的 sendto 继续按连接 endpoint 发送并忽略目标地址；
- dgram socket 的 write 返回 ENOTCONN（还没有 connected UDP）。

## 接收与 poll

- recvfrom：
  - dgram socket 从队列取最早的数据报，复制 min(user_len, dgram_len) 字节；
  - 返回发送者 sockaddr_in；用户用 `MSG_TRUNC` 之外的信息未实现；
  - 队列为空时阻塞，O_NONBLOCK/MSG_DONTWAIT 返回 EAGAIN，pending signal 返回
    EINTR；
- read 对 dgram socket 等同无地址 recvfrom；
- poll：dgram socket 有数据报时 POLLIN，始终可 POLLOUT；没有 POLLHUP/POLLERR；
- getsockname 返回绑定端口；getpeername 对未连接 dgram 返回 ENOTCONN；
- bind 后端口仍受全局 AF_INET 冲突检查；listen/accept/connect 对 dgram 返回
  EINVAL。

## 用户测试

```text
server = socket(AF_INET, SOCK_DGRAM)
bind(server, 127.0.0.1:0)
getsockname(server) -> port
client = socket(AF_INET, SOCK_DGRAM)
sendto(client,"ping", 127.0.0.1:port)
poll(server, POLLIN) == 1
recvfrom(server) == "ping"，来源端口非零
sendto(server,"pong", 来源地址)
recvfrom(client) == "pong"
getsockname(client) -> ephemeral port != 0
close(server/client)
```

关键输出：

```text
kt-demo: AF_INET UDP loopback PASS
```

SMP=1/4/8 通过；独立 fake host smoke 仍为 179 项，审计仍为 0 missing/0
disabled-module dependencies。

## 边界与后续

- 只有本机 127.0.0.1 loopback，没有真实 IP/UDP 协议栈、校验和、分片、ICMP；
- 数据报最大 256B、队列 4；没有 MSG_PEEK/MSG_TRUNC/MSG_MORE；
- 没有 connect/connected UDP、没有 sendmsg/recvmsg/SCM_RIGHTS；
- setsockopt/getsockopt 仍未实现；
- 没有 AF_INET6；没有真实网卡/lwIP；
- Stage 9D 已补 sendmsg/recvmsg 和基础 SOL_SOCKET option；下一步继续 Stage 9E
  的 SCM_RIGHTS/msg_flags/connected UDP，以及 Stage 8 线程组/futex 扩展。
