# Stage 8K：RLIMIT_NOFILE 与 umask 强制执行

Stage 8K 让 Stage 8I 保存的策略真正生效：fd 分配受 RLIMIT_NOFILE 限制，
新建 ramfs/ext4 文件的 mode 应用进程 umask。

## RLIMIT_NOFILE

[`host/host_fs.c`](../host/host_fs.c) 新增 `hostfs_fd_limit()`，读取
[`user_current_nofile_limit()`](../host/user_mode.c)（来自 process policy）：

- host fd 上限取 min(RLIMIT_NOFILE.cur, HOST_FS_MAX_FD=16)；
- `hostfs_alloc_fd` 只从 3 开始寻找低于上限的空闲 fd；
- `hostfs_alloc_fd_from`/fcntl F_DUPFD/F_DUPFD_CLOEXEC 同样限制；
- dup3 检查 newfd < limit；
- limit 低于 3 时不会分配新 fd；
- socket/pipe/eventfd/epoll/openat/dup 等所有走 host 分配器的路径都受影响。

## umask

[`host/host_fs.c`](../host/host_fs.c) 通过 `user_current_umask()` 读取：

- `openat` 创建普通文件时 mode 应用 `& ~umask`；
- `mkdirat` 创建目录时同理；
- ext4 路径把 masked mode 传给 host_ext4_open/host_ext4_mkdir；
- 默认 mode（open 未给 mode 或 mode=0）先取 0644/0755 再应用 umask；
- 既有文件 open 不改变 mode。

## 用户测试

```text
setrlimit(NOFILE, cur=4)
openat("/hello") -> fd 3
openat("/hello") -> -EMFILE (-24)
close(fd 3)
setrlimit(NOFILE, cur=1024)

umask(0077) == 0022
openat("/tmp/umask_probe", O_CREAT|O_RDWR|O_TRUNC, 0666) -> fd
fstat(fd).st_mode & 0777 == 0600
close(fd)
umask(0022) == 0077
umask(0022) 恢复
```

关键输出：

```text
kt-demo: rlimit/umask enforcement PASS
```

SMP=1/4/8 通过；独立 fake host smoke 仍为 179 项，审计仍为 0 missing/0
disabled-module dependencies。

## 边界与后续

- 只强制 RLIMIT_NOFILE；RLIMIT_STACK/DATA/AS/CPU/NPROC/FSIZE/CORE 等尚未强制；
- umask 已应用到 open/mkdir，但没有 uid/gid 权限检查；
- fd 上限仍受 host 固定 16 fd slot 限制；
- Stage 8L 已补 SA_RESTART；下一步：其他 rlimit、线程组/线程定向 pending 和
  Stage 9F SCM_RIGHTS/MSG_TRUNC/真实网络。
