# Stage 9E：connected UDP 与 MSG_PEEK

Stage 9E 补两个 socket 语义：AF_INET UDP 的 connect（保存默认目标后 write/read），
以及 TCP/UDP recvfrom/recvmsg 的 MSG_PEEK（读取但不消费）。

## connected UDP

[`host/host_fs.c`](../host/host_fs.c)：

- `connect` 对 AF_INET dgram：
  - 解析 127.0.0.1:port；未 bind 时自动分配 ephemeral 端口；
  - 设置 `connected=true`、`peer_port`/`peer_addr`，不建立 stream peer，也不需要
    目标端口当前有 listener；
- dgram `sendto` 地址为空时使用已连接的 peer；没有 peer 返回
  EDESTADDRREQ；
- dgram `write` 只在 connected 时可用，调用同一 datagram 发送路径；
- dgram `read` 走既有数据报队列；
- getpeername 对 connected dgram 返回默认目标，未 connect 返回 ENOTCONN；
- socket fd 的 close/dup/fork 仍共享/释放 endpoint 状态。

## MSG_PEEK

- host `HOST_FS_MSG_PEEK` 传入 stream endpoint recv 和 dgram recv；
- stream endpoint peek 从 ring 的 head 开始复制但不移动 head/count；
- dgram peek 复制最早数据报但不弹出队列；
- `recvfrom`/`recvmsg` 的 flags 经库传至 host net ops；
- MSG_DONTWAIT/MSG_PEEK 可组合；阻塞/EINTR 逻辑不变。

## 用户测试

TCP 连接：

```text
sendmsg(client, iov={"hel","lo"}) == 5
recvfrom(accepted, 2, MSG_PEEK) == "he"   # 不消费
recvmsg(accepted, iov={"???","??"}) == 5 -> "hello"
```

UDP：

```text
client connect(server_addr) -> 0
write(client,"cudp") -> 4
server recvfrom == "cudp"
server sendto(client_addr,"back") -> 4
read(client) == "back"
getpeername(client) == server port
```

关键输出：

```text
kt-demo: MSG_PEEK PASS
kt-demo: connected UDP PASS
```

SMP=1/4/8 通过；独立 fake host smoke 仍为 179 项，审计仍为 0 missing/0
disabled-module dependencies。

## 边界与后续

- 没有 MSG_TRUNC/MSG_WAITALL/MSG_OOB/SCM_RIGHTS；MSG_PEEK 只复制最多用户 buffer
  的长度；
- connected UDP 没有 ICMP error queue、SO_ERROR 回填或 disconnect（connect
  AF_UNSPEC）；
- dgram 队列仍 4 深/256B；没有真实 IP/UDP 协议栈；
- Stage 9F 已补 MSG_TRUNC；Stage 8L/8M 已补 SA_RESTART 和线程定向 pending；
  下一步继续 SCM_RIGHTS 或真实网络评估。
