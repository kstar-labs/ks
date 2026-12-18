# Stage 9F：MSG_TRUNC

Stage 9F 实现 recvfrom/recvmsg 的 MSG_TRUNC：数据报大于接收 buffer 时，调用方
得到完整数据报长度，同时只复制 buffer 容量的数据；recvmsg 在 msg_flags 中报告
截断。

## host datagram receive

[`host/host_fs.c`](../host/host_fs.c)：

- 新增 `HOST_FS_MSG_TRUNC=0x20`；
- `hostfs_dgram_recv_index()` 增加 `trunc` 参数；
- 数据报出队前先保存 `dgram_len`；
- 正常 recvfrom 返回复制长度；带 MSG_TRUNC 时返回完整 `dgram_len`，但仍只复制
  min(user_len, dgram_len)；
- MSG_PEEK 与 MSG_TRUNC 可组合：不移动队列，仍返回完整长度；
- stream endpoint 不受影响。

## 库侧

[`syscall_host_net.c`](../vendor/avatar-next/kernel/linux/syscall_host_net.c)：

- `hostnet_recvfrom_handler()` 在 host 返回后按用户 buffer 长度截断
  copy_to_user，返回值保留 host 的 rc（MSG_TRUNC 时为完整长度）；
- `hostnet_recvmsg_handler()` 在 `rc > total_iov_len` 时设置输出
  `msg_flags |= MSG_TRUNC`（常量 0x20）；iov 只填充 total 容量；
- 非 MSG_TRUNC 情况下 host 返回复制长度，行为不变。

## 用户测试

UDP connected client 写 8 字节，server 用 4 字节 buffer + MSG_TRUNC 读取：

```text
write(client,"12345678") == 8
recvfrom(server, buf, 4, MSG_TRUNC) == 8
buf[0..3] == "1234"
```

关键输出：

```text
kt-demo: MSG_TRUNC PASS
```

SMP=1/4/8 通过；独立 fake host smoke 仍为 179 项，审计仍为 0 missing/0
disabled-module dependencies。

## 边界与后续

- MSG_TRUNC 只对 AF_INET dgram endpoint 有完整长度语义；stream 不记录消息边界；
- 没有 MSG_WAITALL/MSG_OOB/MSG_ERRQUEUE；
- 没有 SCM_RIGHTS/ancillary data，recvmsg 的非空 control 仍返回 ENOSYS；
- 没有真实 UDP/IP 协议栈；
- Stage 9G 已补同进程 SCM_RIGHTS；下一步继续跨进程 SCM_RIGHTS/真实网络评估，
  以及 Stage 8N per-thread mask/线程组和 mm 文件映射/COW。
