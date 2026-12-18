# Stage 7A：host-backed 文件/fd 前端与 console/ramfs

> 后续说明：Stage 7C 已把 lwext4 作为 `/ext4/` host 后端接入 kt-demo；Stage 7B
> 之后已补入
> `readv/writev/pread64/pwrite64/pipe2/poll/select/pselect6/fcntl/getdents64`、
> `eventfd2`、`epoll`、最小 TTY ioctl 和 ext4 目录 fd。
> 本报告中“lwext4 尚未开始”和“readv/writev/pipe/poll 尚未开始”的表述对应
> Stage 7A 时点。最新状态见 [stage7b-host-io.md](stage7b-host-io.md) 与
> [stage7c-lwext4.md](stage7c-lwext4.md)。

Stage 7 的目标是把文件 syscall 接回库，同时保持“库负责 ABI 和用户 pointer/errno，
宿主负责 fd 表、路径解析和文件对象”的边界。7A 先完成 host file/fd port、
console/ramfs 基础对象，以及 `openat/read/write/close/fstat/lseek` 的最小闭环；
pipe/tty/poll/epoll 和 lwext4 后置到 7B/7C。

## 特性开关与实现选择

原 `SYSCALL_LAB_ENABLE_FS` 代码直接编译 avatar-next 的 VFS/fd/ext4 实现，依赖
native task 和 native mm。Stage 7 把它拆成两层：

```c
#define SYSCALL_LAB_ENABLE_FS         1  /* Linux file/fd syscall 前端 */
#define SYSCALL_LAB_ENABLE_NATIVE_FS  0  /* 原始 fs/io 实现，Stage 7 保留不接 */
```

- `FS=1, NATIVE_FS=0`：默认 host-backed 路径。`syscall.c` 仍使用原始 switch 和
  Linux syscall 号，file handler 由 `syscall_host_fs.c` 实现，VFS/fd/ext4
  目录不进入 active library。
- `NATIVE_FS=1`：保留的原始 avatar-next 实现位置，仍要求 native task、native mm
  和 VFS/ext4 头；当前 standalone Makefile 尚未把它接回。
- `FS` 不再强制要求 `NATIVE_TASK/MM`；`NATIVE_FS -> FS + NATIVE_TASK + MM` 的
  `#error` 依赖保留。`NET`、`PROC_CREATE`、`EXEC` 的依赖不变。
- `syscall_host_memory.c` 的 copy wrapper 改为按 `!NATIVE_FS` 提供，这样 host FS
  开启时仍复用 memory port 的用户拷贝。

## host file/fd port

[`include/syscall_host.h`](../vendor/avatar-next/include/syscall_host.h) 新增：

- `struct syscall_host_stat`：host 中立的 stat 字段（dev/ino/nlink/mode/uid/gid/
  rdev/size/blksize/blocks/atime/mtime/ctime）。
- `struct syscall_host_file_ops`：当前实现的基本操作：
  `openat/close/read/write/lseek/fstat/newfstatat/getcwd/chdir/faccessat/
  unlinkat/mkdirat/renameat2/ftruncate/fsync/fdatasync/dup/dup3`。
- canonical open flags / `*at` flags / seek / access / renameat2 / file type /
  d_type 常量和 `syscall_lab_set_file_ops()`。
- op 的 path/buffer 都是**内核地址**；用户 pointer 检查由库先做。ops 隐式作用于
  当前进程（与 task ops 相同），宿主自己维护 per-process fd 表。

库侧实现位于
[`kernel/linux/syscall_host_fs.c`](../vendor/avatar-next/kernel/linux/syscall_host_fs.c)：

- `openat`/`read`/`write` 分块经过 host op，用户 buffer 仍由库的 copy wrapper
  访问；
- `lseek`、`fstat`、`newfstatat`、`getcwd`、`chdir`、`faccessat`、`dup`/`dup3`、
  `ftruncate`、`fsync`/`fdatasync`、`mkdirat` 等 handler 已接到 host ops；
- `fstat`/`newfstatat` 把 host stat 转成目标 Linux ABI 的 `struct stat`，
  再走 `copy_to_user`；`fs/kernel_stat.h` 从 avatar-next 原头拷入 vendor include；
- 尚未 host-port 的入口明确返回 `-ENOSYS`：`readv/writev`、`pread64/pwrite64`、
  `fcntl`、`pipe2`、`getdents64`、`readlinkat`、`sendfile`、`mknod`、`ioctl`、
  `poll/select`、`epoll_*`、`eventfd2`，以及 `chmod/chown/utimensat/mount/umount2`；
- AArch64 的 `O_DIRECTORY/O_NOFOLLOW/O_DIRECT/O_LARGEFILE` 会在库内归一化到
  host 使用的 canonical 位布局；x86_64/RISC-V 原样传入；
- 非 native 路径的 `statfs/fstatfs` 暂时返回 `-ENOSYS`，不沿用原生 case 里直接
  `memset` 用户 pointer 的实现。

## fake host 与 smoke test

[`tests/fake_host/fake_host.c`](../tests/fake_host/fake_host.c) 新增一个固定容量的
ramfs/console 文件后端：

- fd 0/1/2 是 console；`/hello` 是预置只读内容，`/tmp/test` 可创建/截断/写；
- 实现 `openat/close/read/write/lseek/fstat/newfstatat`；
- 覆盖 `O_CREAT/O_RDWR/O_TRUNC`、文件偏移、读写返回长度、stat 类型/大小、
  关闭后 `EBADF`、坏路径 pointer 的 `EFAULT`、不存在路径的 `ENOENT` 和 console
  `write`。

smoke test 从 60 项扩展到 **78 项**：

```text
fake host smoke: PASS (78 checks, 0 failures)
```

## kt-demo 的 per-process host FS

- 新增 [`host/include/host_fs.h`](../../host/include/host_fs.h) 和
  [`host/host_fs.c`](../../host/host_fs.c)；
- 每个 `user_mode_process` 内嵌一个 `struct host_fs`，保存该进程的 16 项 fd 表
  和 cwd；`user_process_reset()` 时初始化，stdin/stdout/stderr 对应 console；
- ramfs 的目录/文件 node 是全局共享的（`/`、`/tmp`、`/dev`、`/dev/console`、
  `/hello`），文件有 512 字节固定数据区；这不是通用 VFS，只是 host 后端样例；
- 宿主 file ops 实现 `openat/close/read/write/lseek/fstat/newfstatat/getcwd/chdir/
  faccessat/mkdirat/ftruncate/fsync/fdatasync/dup/dup3`；
  `unlinkat`/`renameat2` 暂未在 kt-demo 后端实现，库返回 `-ENOSYS`；
- `user_syscall_dispatch()` 仍只调用 `syscall_handler()`；文件 syscall 的 ABI
  和用户 pointer 处理全部在库内；
- `Makefile` 增加 `syscall-lab/.../syscall_host_fs.c` 和 `host/host_fs.c`；
  kt-demo 以 `-DSYSCALL_LAB_ENABLE_FS=1` 显式选择 host FS。

[`user/demo_user.c`](../../user/demo_user.c) 增加文件闭环断言：

```text
openat(O_CREAT|O_RDWR|O_TRUNC) -> write -> lseek(0) -> read
-> fstat(size/mode) -> close -> read(fd) == -EBADF
-> newfstatat(size) -> 坏 path pointer == -EFAULT
-> 不存在路径 == -ENOENT
```

输出中的 `host fd/ramfs ... PASS` 即该测试。`socket` 仍然关闭，因此会看到一条
内部 canonical 号 198 的预期 `Unknown syscall` 日志。

## 构建与测试结果

```sh
cd /home/ajax/Desktop/Project/Kernel/task_lab_demo/kt-demo/syscall-lab
make clean && make
make audit
```

```text
fake host smoke: PASS (78 checks, 0 failures)

arch: ARCH_X86_64=1 ARCH_AARCH64=0 ARCH_RISCV64=0
host include dirs: .../tests/fake_host/include
active source files: 26 (excluded by flags/arch: 45)
resolved include paths: 17
host-resolved include paths: 5
missing include paths: 0
headers behind disabled modules: 0
```

kt-demo：

```sh
cd /home/ajax/Desktop/Project/Kernel/task_lab_demo/kt-demo
make clean && make SMP=4 && make run SMP=4
```

关键输出：

```text
kt-demo: hello from user mode (write/exit_group)
kt-demo: user raw CPL3/syscall PASS
[syscall] Unknown syscall: 9999
[syscall] Unknown syscall: 198
kt-demo: hello from static PIE (RELATIVE reloc + BSS)
kt-demo: host fd/ramfs openat/read/write/close/fstat/lseek PASS
kt-demo: syscall identity/time/EFAULT/ENOSYS PASS
kt-demo: user static PIE PASS
kt-demo: user multi-task PASS (... yields=8)
kt-demo: user mode PASS
kt-demo: PASS
```

SMP=1/4/8 均通过；7A 完成后尚未做 pipe/poll/epoll 的 host port。

## 仍未完成

- Stage 7B：`readv/writev`、`pread/pwrite`、`getdents64`、pipe/tty、poll/select、
  epoll/eventfd、fcntl/dup 的完整宿主语义；
- Stage 7C：把 lwext4 作为 host 文件后端接入，替换或扩展 ramfs；
- 文件 `umask` 尚未通过 host task ops 传给 openat；由宿主决定创建权限；
- 用户 pointer 错误返回已覆盖文件路径和读写，但用户 #PF 修复仍未实现；
- 用户任务仍 pin 在 CPU0，host 文件后端没有 SMP 锁（当前用户路径不会并发进入）；
- `NATIVE_FS=1` 的原始 fs/io 源仍保留，但 standalone Makefile 未编入，未做回归。
