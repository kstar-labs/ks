# Stage 9B：AF_INET 127.0.0.1 loopback TCP

Stage 9B 在 Stage 9A 的 endpoint/ring 模型上加入 AF_INET SOCK_STREAM 的
bind/listen/accept/connect，支持本机 127.0.0.1 的内存 loopback 连接。

## host socket 状态

`host/host_fs.c` 的 `host_fs_socket` 扩展：

```c
uint8_t domain;            /* AF_UNIX / AF_INET */
bool listening;
bool connected;
int backlog;
uint16_t local_port, peer_port;
uint32_t local_addr, peer_addr;   /* 原始 network-order 地址 */
int pending[8];
int pending_count;
```

并新增 `struct hostfs_sockaddr_in` 和 host-order/network-order 端口转换。

## bind / listen

- `bind` 只接受 AF_INET、`sockaddr_in` family=AF_INET、地址 `0.0.0.0` 或
  `127.0.0.1`；端口 0 从 40000..49999 分配空闲端口；端口冲突返回 EADDRINUSE；
- `listen` 要求 AF_INET、未连接；未绑定时自动分配 loopback 端口；backlog
  限制到 1..8；不能重复 listen。

## connect / accept

- `connect`：
  - 目标必须是 127.0.0.1 的非零端口；
  - 在全局 socket pool 内查找 listening 且 `local_port` 匹配的 endpoint；
  - 无监听者返回 ECONNREFUSED；全队列满返回 EAGAIN；
  - 新分配一个 server endpoint（refs=1，作为 pending queue 的引用），与 client
    endpoint 建立 peer 关系并放入 listener pending queue；
  - client 未 bind 时分配 ephemeral 端口；
- `accept`：
  - 无 pending 时按 fd O_NONBLOCK/accept4 flags 返回 EAGAIN，否则
    `hostfs_sleep_ms(1)` 等待；
  - 分配 fd 并把 pending endpoint 的引用转为 fd 引用；
  - accept4 的 SOCK_NONBLOCK/SOCK_CLOEXEC 设置到新 fd；
  - 返回 peer（client）sockaddr_in；
  - listener 最后关闭时 drain pending endpoint，并让 client peer=-1；
- 关闭/dup/fork copy 继续维护 endpoint refs；listener pending 队列引用单独计数。

## 地址与 poll

- `getsockname`/`getpeername` 对 AF_INET 返回 family/port/addr；getpeername 在
  未连接时返回 ENOTCONN；
- recvfrom 的 AF_INET 地址输出返回 peer sockaddr_in；
- 读写、poll、shutdown 继续复用 endpoint ring；
- `socket(AF_INET6,...)` 仍返回 EAFNOSUPPORT；UDP/sendmsg/recvmsg 未实现。

## 用户测试

`demo_user.c` 增加 `bind`(49)、`listen`(50)、`connect`(42)、`accept`(43)、
`getsockname`(51)、`getpeername`(52) 包装和 `sockaddr_in`/htons/htonl 辅助：

```text
listener = socket(AF_INET, SOCK_STREAM)
bind(listener, 127.0.0.1:0)
listen(listener, 4)
getsockname(listener) -> port != 0
client = socket(AF_INET, SOCK_STREAM)
connect(client, 127.0.0.1:port)
accept(listener) -> accepted, client addr/port 非零
write(client,"tcp") -> read(accepted)=="tcp"
write(accepted,"srv") -> read(client)=="srv"
getpeername(client) -> port == listener port
getsockname(client) -> local port != 0
close(client/accepted/listener)
```

关键输出：

```text
kt-demo: AF_INET loopback TCP PASS
```

SMP=1/4/8 通过；独立 fake host smoke 仍为 179 项，审计仍为 0 missing/0
disabled-module dependencies。

## 边界与后续

- 这是内存 loopback endpoint，不是完整 TCP：没有序列号、窗口、重传、拥塞、
  连接状态机、半关闭队列、TIME_WAIT、RST；
- 没有 AF_INET6；没有 UDP/datagram；
- 没有 sendmsg/recvmsg、SCM_RIGHTS；
- setsockopt/getsockopt 未实现，没有 SO_REUSEADDR/SO_RCVBUF 等；
- Stage 8J 已补 accept 阻塞等待的 EINTR；
- pending 队列最多 8，ephemeral 端口范围有限，listener 关闭会丢弃 pending；
- 无真实网卡/协议栈/lwIP；
- Stage 9C 已补 UDP loopback datagram；下一步 Stage 9D：sendmsg/recvmsg/
  setsockopt，同时继续 Stage 8 的线程组生命周期和 futex 扩展。
