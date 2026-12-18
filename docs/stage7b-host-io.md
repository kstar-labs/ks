# Stage 7B：host I/O、目录/fcntl 与事件等待（核心完成）

Stage 7B 把 `readv/writev`、`pread64/pwrite64`、`pipe2`、`poll/ppoll`、
`select/pselect`、`fcntl`、`getdents64`、`eventfd2`、`epoll` 与最小
TTY/ioctl 接回 host-backed 库。核心入口已完成；信号唤醒/`EINTR`、fcntl
文件锁和目录 dirfd 等增强留到后续阶段。

## host API

[`syscall_host.h`](../vendor/avatar-next/include/syscall_host.h) 已增加：

```c
struct syscall_host_pollfd {
    int32_t fd;
    uint16_t events;
    uint16_t revents;
};

struct syscall_host_termios {
    uint32_t c_iflag, c_oflag, c_cflag, c_lflag;
    uint8_t c_line;
    uint8_t c_cc[19];
};

struct syscall_host_winsize {
    uint16_t ws_row, ws_col, ws_xpixel, ws_ypixel;
};

struct syscall_host_epoll_event {
    uint32_t events;
    uint64_t data;
};

struct syscall_host_dirent64 {
    uint64_t d_ino;
    int64_t d_off;
    uint16_t d_reclen;
    uint8_t d_type;
    char d_name[];
};
```

以及 `SYSCALL_LAB_POLL*`、`SYSCALL_LAB_F_*`、`SYSCALL_LAB_FD_CLOEXEC`、
`SYSCALL_LAB_DIRENT64_RECLEN()` 等常量/宏。`struct syscall_host_file_ops` 新增：

```c
int64_t (*fcntl)(int fd, int cmd, uint64_t arg);
int64_t (*getdents64)(int fd, void *kbuf, uint64_t count);
int64_t (*eventfd2)(uint32_t initval, int flags);
int64_t (*ioctl)(int fd, uint32_t request, void *kbuf, uint64_t len);
int64_t (*epoll_create1)(int flags);
int64_t (*epoll_ctl)(int epfd, int op, int fd, uint32_t events,
                     uint64_t data);
int64_t (*epoll_pwait)(int epfd, struct syscall_host_epoll_event *events,
                       int maxevents, int timeout_ms);
int64_t (*pipe2)(int fds[2], int flags);
int64_t (*poll)(struct syscall_host_pollfd *fds, uint32_t nfds,
                int timeout_ms);
```

以及 `SYSCALL_LAB_EFD_*` 常量。`getdents64` 在宿主维护目录位置，向内核 buffer
填 Linux dirent64 记录；库负责用户 buffer copy。`pipe2`/`poll` 的语义与上一次
提交相同。

## 库侧实现

[`syscall_host_fs.c`](../vendor/avatar-next/kernel/linux/syscall_host_fs.c)：

- 原来的 `read`/`write` 拆成内部 `hostfs_read_user()` / `hostfs_write_user()`；
- `readv`/`writev`：逐项 copy `kernel_iovec`，限制 `iovcnt <= 1024`；
- `pread64`/`pwrite64`：通过 host `lseek` 保存偏移、seek 到目标偏移、复用
  `read`/`write`，最后恢复偏移；`lseek` 不支持的 fd 返回 `-ESPIPE`；
- `pipe2`：先验证用户 `int[2]`，调用 host `pipe2`，复制失败时关闭 fd；
- `poll`/`ppoll`：复制用户 `pollfd` 数组，`ppoll` 的 `timespec` 换算为毫秒；
  最多 128 个 fd，返回后回写 `revents` 并重新计数；
- `select`/`pselect6`：复制并解析 1024-bit fd_set，把被选中的 fd 转成
  `pollfd` 调用 host `poll`，再按 POLLIN/POLLOUT/POLLERR/POLLHUP 映射回
  read/write/except 集合；最多 128 个被选中的 fd，超时分别解析 `timeval`/
  `timespec`，`pselect` 的 sigmask 目前忽略；host 返回 POLLNVAL 时转成 `-EBADF`；
- `fcntl`：把 fd/cmd/arg 交给 host；不支持的命令由 host 返回错误；
- `eventfd2`：把 initval/flags 交给 host，返回 host fd；
- `ioctl`：截断 32-bit request；`FIONBIO` 通过 host fcntl 切换 O_NONBLOCK；
  TTY 请求在 `kernel_termios` 与 host-neutral termios 之间转换；未知请求返回
  `-ENOTTY`；
- `epoll_create1/epoll_ctl/epoll_pwait`：按目标架构的 epoll_event 布局复制
  用户数据（x86_64 packed 12-byte，AArch64 16-byte），最多 64 项；等待委托
  host `epoll_pwait`；
- `getdents64`：最多分配 4 KiB 内核 buffer，验证用户范围，调用 host 后回写；
  不解析记录内容；
- 用 `_Static_assert` 固定 `pollfd` 的 8-byte 布局和 dirent64 的 19-byte header；
- 未接回的入口仍返回 `-ENOSYS`。

## kt-demo 宿主

[`host/host_fs.c`](../host/host_fs.c) 与
[`host/ext4_backend.c`](../host/ext4_backend.c)：

- 全局 pipe pool（4 个 pipe，256-byte ring buffer）；fd 引用计数和
  `dup`/`dup3`/close 维护 reader/writer 计数；
- pipe `read`/`write` 空或满时按 `O_NONBLOCK` 返回 `-EAGAIN`，否则通过
  `kt_task_sleep_until_ns()` 分片等待；
- `poll` 对 console/ramfs/ext4/pipe 计算就绪位，支持 `POLLIN`、`POLLOUT`、
  `POLLHUP`、`POLLERR`；超时以 1 ms 粒度的 task sleep 重新检查；
- `fcntl` 支持 `F_GETFD/F_SETFD/F_GETFL/F_SETFL/F_DUPFD/F_DUPFD_CLOEXEC`；
  `F_GETFL` 只返回 access mode 和状态位，不泄露 `O_CREAT/O_TRUNC/O_CLOEXEC`
  等 open-time 标志；`F_DUPFD*` 会按 minfd 分配并复制 fd 引用；
- ramfs `getdents64`：用目录 node 的 path 扫描直接子节点，提供 `.`、`..` 和
  children（最多 16 个 node），通过 fd offset 维护读取位置；
- ext4 `getdents64`：新增独立的目录 handle pool
  （`host_ext4_dir_open/dup/close/fstat/getdents`），用 lwext4 的
  `ext4_dir_entry_next()` 逐项取出并转成 dirent64；未装下的 entry 会存入
  pending 槽，避免消费后丢失；
- host_fs 新增 `HOST_FS_FD_EXT4_DIR` fd 类型；`openat` 对 ext4 目录返回目录
  fd，`fstat` 返回目录 stat，`read`/`write`/`lseek` 对目录返回 `-EISDIR`；
- eventfd pool（4 个）：counter、EFD_SEMAPHORE 标志、refcount；`read`/`write`
  按 8-byte 语义更新 counter，空/满时按 O_NONBLOCK 或 task sleep 处理；`poll`
  报告 POLLIN/POLLOUT；`fcntl` 的 O_NONBLOCK 和 dup/close 引用计数都生效；
- epoll pool（4 个实例，每实例 64 项）：level-triggered 就绪通过 host poll
  重新计算；支持 ADD/DEL/MOD、EPOLLIN/OUT/ERR/HUP、用户 data 回传和 fd 关闭
  时从 owner epoll 中移除项；不实现嵌套 epoll、EPOLLET/EPOLLRDHUP；
- console termios/winsize 全局状态；仅 console fd 支持 TCGETS/TCSETS*/
  TIOCGWINSZ/TIOCSWINSZ；无真实 TTY 输入；
- `hostfs_release_fd()`/`hostfs_dup_into()` 统一维护 ext4 文件、ext4 目录、
  pipe 和 eventfd 的引用计数；进程复位时关闭全部 host 资源。

## fake host 与用户验证

- fake host 增加 pipe pool、目录 `/tmp`、`fcntl`、`getdents64`、eventfd pool、
  select、epoll 和最小 ioctl 测试，Stage 7B 时点 smoke test 为 **166 checks**
  （Stage 8B 后当前为 179）；fake host
  的 poll 立即返回，不模拟阻塞；
- 用户测试在 ramfs 文件上增加 `pwrite64`/`pread64` 和
  `F_GETFD/F_SETFD/F_GETFL/F_DUPFD_CLOEXEC/F_SETFL`；
- 用户测试打开 `/tmp` 和 `/ext4/` 目录做 `getdents64`，分别找到
  `syscall_lab_fs` 和 `lwext4_test`，并验证 ext4 目录 `fstat` 的 `S_IFDIR`；
- pipe/poll 测试仍然覆盖 `writev -> poll(POLLIN) -> readv`、2 ms 超时、
  writer 关闭后的 HUP 和 read 返回 0；
- eventfd 测试覆盖普通 counter 读写、poll(POLLIN)、EFD_SEMAPHORE 逐次读取 1 和
  EFD_NONBLOCK 对空 counter 返回 `-EAGAIN`；select/pselect 测试在 pipe 上验证
  readfds/writefds 就绪、2 ms 超时和 pselect6；
- epoll 测试覆盖 create1、ADD 重复返回 `-EEXIST`、空等待、eventfd 就绪、
  MOD 改监听事件/data、DEL 后等待为空；TTY 测试覆盖 TCGETS/TCSETS 回读、
  TIOCGWINSZ、未知请求 `-ENOTTY`、坏指针 `-EFAULT`、FIONBIO 和管道空读
  `-EAGAIN`。

关键输出：

```text
kt-demo: fcntl/getdents64 ramfs+ext4 PASS
kt-demo: pipe/poll/readv/writev PASS
kt-demo: eventfd/select PASS
kt-demo: epoll PASS
kt-demo: tty ioctl PASS
```

验证结果：

```text
fake host smoke: PASS (166 checks, 0 failures)
missing include paths: 0
headers behind disabled modules: 0
kt-demo SMP=1/4/8: PASS
```

## 后续增强/边界

- poll/select/epoll 的信号唤醒/`-EINTR`（依赖 Stage 8 signal）；
- `fcntl` 的文件锁命令（F_GETLK/F_SETLK/F_SETLKW）；
- ext4 目录 fd 作为 *at 相对路径的 dirfd、目录 lseek/rewind；
- epoll 嵌套、EPOLLET/EPOLLRDHUP 和按 open-file-description 的关闭语义；
- TTY 输入、FIONREAD/TIOCGPGRP 等扩展 ioctl；
- fd 数量、pipe 容量、poll/readv 上限的进一步扩大。

## 当前限制

- poll 最多 128 个 fd；select 的 fd_set 支持 1024 bit，但一次最多 128 个被
  选中的 fd；epoll 每次最多返回 64 项；readv/writev 最多 1024 个 iovec；
  4 个 pipe（每个 256 字节）、4 个 eventfd 和 4 个 epoll 实例；
- getdents64 每次最多 4 KiB；ramfs 目录条目顺序依赖 node 顺序，删除/新增后
  offset 可能指向变化；ext4 目录 d_off 只是递增 cookie，不支持用 lseek 精确定位；
- `pread64`/`pwrite64` 通过 lseek 模拟，不是宿主原子接口；
- poll/select 超时是 1 ms 睡眠回收，不是 event 驱动；没有信号唤醒；
- ext4/open-file/dir pool 和 lwext4 缓存没有 SMP 锁；用户任务仍 pin 在 CPU0。
