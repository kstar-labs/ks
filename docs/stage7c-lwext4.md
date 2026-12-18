# Stage 7C：lwext4 作为 kt-demo 的 ext4 host 后端

> 后续说明：Stage 7B 之后已补入
> `readv/writev/pread64/pwrite64/pipe2/poll/select/pselect6/fcntl/getdents64`、
> `eventfd2`、`epoll`、最小 TTY ioctl 和 ext4 目录 fd，
> 因此本报告“Stage 7B 尚未实现”和“没有 readv/writev/pipe/poll/目录 fd/fcntl”
> 的表述只对应 Stage 7C 时点；最新状态见
> [stage7b-host-io.md](stage7b-host-io.md)。

Stage 7C 在 kt-demo 内引入 avatar-next 的 first-party lwext4 源码，用它格式化并挂载
一个 RAM 块设备，挂载点为 `/ext4/`。库侧没有新增 ext4 依赖：文件 syscall 仍通过
`syscall_host_file_ops`，路径 `/ext4/...` 只是 host_fs 在宿主内部路由到 lwext4。

## 构建与移植

- vendored 源码：`vendor/lwext4/{include,src}`，来源为 avatar-next 的
  `fs/ext4/lwext4`（commit `42698f9527ad1c6cfb1f95b07dfd2990de4d37e7`），保留
  `LICENSE`；另补了它依赖的 `vendor/lwext4/include/rbtree.h`。
- `vendor/lwext4/port/generated/ext4_config.h` 来自 avatar-next，kt-demo 版改动：
  - `CONFIG_JOURNALING_ENABLE=0`（本阶段不做 journal）；
  - 单 block device、单 mountpoint；
  - 其余保持 own errno/oflags/assert、user malloc、ext4 extent 配置。
- 新增 freestanding libc shim：`host/lwext4_include` 的
  `stdint/stddef/stdbool/stdarg/limits/inttypes/stdlib`，以及
  `host/lib/lwext4_alloc.c` 的 1 MiB 静态堆。
- host C runtime 补齐 lwext4 需要的 `memmove/strcpy/strncpy/strncmp` 和 `qsort`
  （`host/lib/string.c`、`host/lib/qsort.c`）。
- lwext4 源码以 `-w` 编译；kt-demo 自己的 `host/ext4_backend.c`、allocator 和
  libc 适配仍使用 `-Werror`。
- 构建新增 `-Ihost/lwext4_include -Ivendor/lwext4/{include,port}` 和
  `CONFIG_USE_DEFAULT_CFG=0`；lwext4 源码加入 `LWEXT4_OBJS`，不进入 library 的
  `LIB_SOURCES`。

## RAM blockdev 与挂载

- 8 MiB BSS RAM 盘，512-byte 物理块，1 KiB/4 KiB 逻辑 ext4 block；
- 启动时调用 `ext4_mkfs()` 创建一个 ext4 文件系统，再
  `ext4_device_register()` + `ext4_mount("ktram0", "/ext4/", false)`；
- 不创建 journal，不调用 journal start；每次启动重新格式化；
- 目前没有 virtio/ATA 磁盘驱动，因此这是 RAM blockdev 上的 ext4，不是持久磁盘。

## host 路由

- `host_fs` 增加 `HOST_FS_FD_EXT4` fd 类型；路径解析后，以 `/ext4/` 开头的路径走
  `host/ext4_backend.c`，其余仍走 ramfs/console；
- 全局 lwext4 open-file pool（最多 16 个 handle，带 refcount），per-process fd 表
  只保存 handle index；
- 支持：`openat/read/write/lseek/fstat/close/dup/dup3/ftruncate/fsync`、
  `newfstatat`、`faccessat`、`mkdirat`；`host_ext4` 还实现了 unlink/rename API，
  但 host_fs 尚未把对应 host ops 接上；
- `fstat` 使用 `ext4_mode_get`、`ext4_raw_inode_fill`、`ext4_fsize` 填
  host-neutral stat；库再转换成目标 Linux `struct stat`；
- 目录 fd 和 `getdents64` 尚未实现；对 `/ext4/` 目录的 open 会返回
  `-EISDIR/-ENOSYS`。用户测试只用 `/ext4/lwext4_test` 普通文件。

## 用户验证

[`host/user_mode.c`](../../host/user_mode.c) 初始化时注册 lwext4 backend，启动输出：

```text
kt-demo: lwext4 ext4 mounted at /ext4/ (RAM blockdev)
```

[`user/demo_user.c`](../../user/demo_user.c) 增加 `/ext4/lwext4_test` 闭环：

```text
openat(O_CREAT|O_RDWR|O_TRUNC) -> write -> lseek(0) -> read
-> fstat(size/mode) -> close -> newfstatat(size)
```

关键输出：

```text
kt-demo: lwext4 ext4 mounted at /ext4/ (RAM blockdev)
kt-demo: host fd/ramfs openat/read/write/close/fstat/lseek PASS
kt-demo: lwext4 ext4 openat/read/write/fstat PASS
```

SMP=1/4/8 均已通过。库自身的 standalone smoke test/audit 仍通过，Stage 7B 的
pipe/tty/poll/epoll 尚未实现。

## 边界

- 该 ext4 只在 RAM 中，重启即丢失；没有真实块设备和持久化；
- journal 关闭；xattr 关闭；
- 没有 ext4 目录 fd、getdents64、readv/writev、pipe、poll/epoll 和 fcntl；
- lwext4 全局缓存和挂载状态没有 SMP 锁；当前用户任务仍 pin 在 CPU0，且文件
  syscall 在关中断的 syscall 上下文执行；
- `/ext4` 没有暴露成 ramfs 目录，`chdir("/ext4")` 和 `openat("/ext4", ...)`
  目前不可用；
- 库代码不包含 `ext4_*` 符号；如果后续需要 native FS，可继续使用
  `SYSCALL_LAB_ENABLE_NATIVE_FS` 保留的路线。
