# Stage 8E：host execve 与进程映像替换

Stage 8E 在 host 模式接通 `execve`：库把用户路径/argv/envp 复制成内核
字符串，宿主加载只读可执行文件、替换当前用户地址空间、重建初始栈和
trap frame。当前 exec 的可执行文件来自 kt-demo ramfs 中的内置只读
`/demo`（内容为嵌入的 user static PIE ELF）。

## host task port

[`syscall_host.h`](../vendor/avatar-next/include/syscall_host.h) 新增：

```c
int (*exec_current)(const char *path, char *const argv[],
                    char *const envp[], void *frame);
```

[`syscall_host_task.c`](../vendor/avatar-next/kernel/linux/syscall_host_task.c)
提供 `syscall_lab_exec_current()`；未注册时返回 `-ENOSYS`。

## 库侧

- `SYSCALL_LAB_ENABLE_EXEC` 在 host 模式不再要求 native task/mm；kt-demo 以
  `-DSYSCALL_LAB_ENABLE_EXEC=1` 构建；
- `syscall.c` 的 host 模式 `execve` 调用 `host_execve_handler()`；
  `execveat` 暂返回 `-ENOSYS`；
- `host_execve_handler()`：
  - 复制 path（128 字节上限）；
  - 从用户 argv/envp 指针数组逐项复制字符串，每向量最多 8 项、512 字节；
  - 路径/argv/envp 坏指针返回 `-EFAULT`，向量过长/过多返回 `-E2BIG`；
  - 调用 host `exec_current`；成功时宿主已改写 trap frame。

## kt-demo 宿主

- [`host/host_fs.c`](../host/host_fs.c)：
  - ramfs 单文件上限从 512 提升到 32768 字节；
  - 启动时把嵌入的 user ELF 复制到 `/demo`，设为只读（0555）；
  - 新增 `host_fs_close_cloexec()`，exec 前关闭 O_CLOEXEC fd；
  - 新增 `host_fs_load_executable()`：只接受当前 fs 路径解析后、read_only 的
    ramfs 普通文件；返回节点数据指针和大小；ext4/非只读文件返回 `-EACCES`；
  - read-only 节点拒绝写打开、O_TRUNC/O_APPEND、write 和 ftruncate；
- [`host/user_mode.c`](../host/user_mode.c)：
  - `host_exec_current()` 先验证并取得 `/demo` 映像；
  - 解除当前进程所有用户映射，保留 fd 表（关闭 CLOEXEC）、pid/parent/child 状态；
  - 调用现有 `user_elf_load()` 重新映射 ELF、设置 heap base、建立只带 argv[0]
    的初始栈，并重置 fs_base；
  - `arch_tlb_local_flush_all()` 清除当前 root 的旧用户 TLB；
  - 清零 trap frame 的 GPR/vector/error，设置新 `rip=entry`、`rsp=user_rsp`、
    `cs=0x23`、`ss=0x2B`、`rflags=0x202`；库返回后 RAX 为 0；
  - 当前只传递 argv[0]，envp 传给宿主但暂未落到新栈。

## 测试

父进程测试：

```text
execve("/missing", argv, NULL) == -ENOENT
open("/demo", O_RDWR) == -EACCES
open("/hello", O_RDONLY|O_CLOEXEC) 得到 fd 3
fork()
  child: execve("/demo", ["exec-child"], NULL)
         新映像在 argv[0]=="exec-child" 分支检查 fd 3 已关闭（O_CLOEXEC）
         打印 "kt-demo: exec image running"，exit(43)
  parent: wait4 == child，status == (43<<8)，close(fd 3)
```

关键输出：

```text
kt-demo: exec image running
kt-demo: execve PASS
```

SMP=1/4/8 通过；独立 fake host smoke 仍为 179 项，审计仍为 0 missing/0
disabled-module dependencies。

## 边界与后续

- exec 只支持内置只读 `/demo` 映像，尚无通用 ELF 文件验证、`/ext4/` exec、
  shebang/脚本和 setuid；
- 新栈只写入 argv[0]；argv[1..]、envp 和 auxv 尚未传递；
- `execveat` 未实现；exec 失败时保持进程不变；
- ELF 加载器仍假定映像受信任（启动 loader 语义），因此只允许 read_only 节点；
- `/demo` 使 ramfs 节点表静态占用约 512 KiB；文件上限 32 KiB；
- Stage 8F 已补入 host signal，Stage 8G 已补入 CLONE_VM 线程，Stage 8H 已补入
  基本 futex；下一步继续 Stage 8：rlimit/times/umask/prctl，以及 EINTR/阻塞
  唤醒。
