# Stage 9I：MSG_WAITALL（stream）

Stage 9I 在 host stream socket 接收路径实现 MSG_WAITALL：阻塞模式下持续接收，
直到用户 buffer 填满、EOF、错误或（非阻塞时）返回已有数据。

## host receive

[`host/host_fs.c`](../host/host_fs.c)：

- 新增 `HOST_FS_MSG_WAITALL=0x100`；
- `hostfs_net_recvfrom()` 的 stream 分支：
  - MSG_WAITALL 且非 MSG_PEEK 时循环调用 `hostfs_socket_recv_endpoint()`；
  - 每次追加到 buffer；EOF（0）停止；错误且尚未收到数据时返回错误；
  - 非阻塞 socket 在拿到一批数据后立即返回（Linux 非阻塞语义）；
  - MSG_PEEK 不与 MSG_WAITALL 组合循环；
  - dgram 分支保持单数据报语义，忽略 MSG_WAITALL；
- addr/addrlen 和后续库侧 copy/recvmsg 逻辑不变。

## 用户测试

TCP 连接上，worker 线程先写 2 字节 `"ab"`，`nanosleep 5ms` 后再写 3 字节
`"cde"`；主线程在 `recvfrom(accepted, buf, 5, MSG_WAITALL)` 阻塞，最终得到
5 字节 `"abcde"`。没有 MSG_WAITALL 时 host 会在只收到 `"ab"` 后返回。

关键输出：

```text
kt-demo: MSG_WAITALL PASS
```

SMP=1/4/8 通过；独立 fake host smoke 仍为 179 项，审计仍为 0 missing/0
disabled-module dependencies。

## 边界与后续

- MSG_WAITALL 只在 stream socket 有效；dgram 忽略；
- 没有 MSG_OOB/MSG_ERRQUEUE；
- 没有真实 TCP 状态机/窗口/重传；
- 下一步：Stage 8 线程组 exit_group/自动回收、COW，或网络剩余 option/真实栈
  评估。
