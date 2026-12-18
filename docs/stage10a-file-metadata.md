# Stage 10A — 文件元数据、链接与 statfs host ops

版本：0.2.0。

这一阶段把原本固定返回 ENOSYS/EPERM 的文件元数据入口变成宿主可实现的
文件系统 port。库只负责 Linux ABI 和用户指针；权限、inode 属性、符号链接、
硬链接、文件系统统计和时间戳由宿主 file ops 提供。

## 新增 host ops

`ks_host.h` 的 `struct ks_host_file_ops` 新增 11 个函数指针：

```c
int64_t (*readlinkat)(int dirfd, const char *path, char *buf, uint64_t len);
int64_t (*mknodat)(int dirfd, const char *path, int mode, uint64_t dev);
int64_t (*chmodat)(int dirfd, const char *path, int mode, int flags);
int64_t (*fchmod)(int fd, int mode);
int64_t (*chownat)(int dirfd, const char *path, uint32_t uid,
                   uint32_t gid, int flags);
int64_t (*fchown)(int fd, uint32_t uid, uint32_t gid);
int64_t (*utimensat)(int dirfd, const char *path,
                     const struct ks_host_timespec *times, int flags);
int64_t (*statfs)(const char *path, struct ks_host_statfs *out);
int64_t (*fstatfs)(int fd, struct ks_host_statfs *out);
int64_t (*linkat)(int olddirfd, const char *oldpath, int newdirfd,
                  const char *newpath, int flags);
int64_t (*symlinkat)(const char *target, int newdirfd,
                     const char *linkpath);
```

同时新增两个 host 公共结构：

- `struct ks_host_timespec`：`utimensat` 的 64 位 timespec；
- `struct ks_host_statfs`：与 x86_64/asm-generic `struct statfs`
  对齐的 120 字节结果，库转换为用户 ABI。

file ops 从 27 个增加到 38 个；全部 host ops 从 95 个增加到 106 个。

## 新增/恢复的 syscall

A 批原先估计 16 个；实现时顺带把此前没有 x86_64 翻译的
`symlinkat(266)` 接上，因此本次共增加 17 个有 handler 路径的 raw syscall：

```text
readlink readlinkat
mknod mknodat
chmod fchmod fchmodat
chown fchown fchownat
utimensat
statfs fstatfs
link linkat symlink symlinkat
```

参数布局调整：

- x86_64 `link(old,new)` → `linkat(AT_FDCWD,old,AT_FDCWD,new,0)`；
- x86_64 `symlink(target,linkpath)` →
  `symlinkat(target,AT_FDCWD,linkpath)`；
- 之前未翻译的 raw 266 `symlinkat` 现在直接进入 `symlinkat_handler`。

`link`/`linkat` 在宿主未注册 `linkat` op 时仍返回 `-EPERM`，保留 dropbear
生成 host key 时依赖 EPERM 回退的行为。其它新入口在对应 op 为 NULL 时返回
`-ENOSYS`。

## 语义边界

- `readlink`/`readlinkat` 不做 NUL 结尾，返回写入用户缓冲区的字节数；当前库
  的临时目标缓冲区上限是 1024 字节（宿主实现可以返回更长目标，但库一次只
  向宿主提供最多 1024 字节）。
- `chmod`/`fchmod`/`fchmodat` 只转发 mode；类型位由宿主保留，权限检查由宿主
  负责。
- `chown`/`fchown`/`fchownat` 中 `uid/gid == (uint32_t)-1` 表示不修改，由宿主
  解释；库不在这里做特权检查。
- `utimensat` 的 `times == NULL` 表示由宿主设当前时间；特殊值
  `UTIME_NOW`/`UTIME_OMIT` 也由宿主解释。
- `statfs`/`fstatfs` 使用 120 字节目标 ABI；库内 `struct kernel_statfs` 有
  `_Static_assert`，宿主结构也有对应大小检查。
- `mknodat` 的 mode/dev 原样交给宿主；`symlinkat` 的目标字符串和链接路径分开
  拷贝。
- `fchmodat`/`fchownat` 的 flags 原样转发；当前 x86_64 `fchmodat` 没有 flags
  参数，库传 0。

## 测试

fake host 扩展了文件对象模型（mode/uid/gid/nlink、符号链接目标、时间戳）并
实现全部 11 个新 ops。`tests/fake_host/fake_host.c` 新增
`test_file_metadata()`，覆盖：

```text
fchmod fchown fchmodat fchownat chmod chown utimensat
mknod mknodat statfs fstatfs
symlink readlink readlinkat symlinkat
link linkat
```

smoke 从 179 项增加到 **239 项**，全部通过。

STB 单头的 `tests/stb_check` 也新增了一个最小 `statfs` host op 并实际运行
`statfs`，同时验证没有 `linkat` op 时 `link` 仍返回 `-EPERM`。

## 当前覆盖计数

以当前 0.3.0 源码为准：

```text
x86_64 显式翻译 raw syscall：169
全功能宏 + host ops 全实现时有 handler 路径：127
默认 STB 功能门（FS=1，PROC_CREATE/EXEC/NET=0）：107
handler 固定 ENOSYS：21
显式桩：21
```

`169 = 127 + 21 + 21`。默认比全功能少 20 个（socket 族 16 个 +
`clone/fork/vfork/execve` 4 个）。

剩余 21 个始终 ENOSYS 的 handler 包括 `sendfile/readahead`、
`mount/umount2`、身份/进程组/会话、`sigaltstack`、robust list 等；
21 个显式桩包括 xattr 12 个、`waitid`、`execveat`、itimer、`madvise`、
`msync`、`sync`、`membarrier`、`rseq`。这些需要后续 Stage 10B/10C 的
任务/信号/定时器/挂载 port。

## 后续

- Stage 10B：身份/进程组/会话（setuid/gid/resuid/resgid、get/setgroups、
  process group/session、personality 等）。
- Stage 10C：signal/timer/misc（sigaltstack、robust list、itimer、waitid、
  execveat、sendfile/readahead、mount/umount、xattr 等）。
- `unlink/rename` 家族和 `getrusage`/`reboot` 的 host 侧实现已在 kt-demo
  补齐；加上本批 11 个 file ops，kt-demo 现在注册 106/106 个 host ops，
  达到 127 个可用 handler 路径上限。
