# Stage 6：syscall-lab 接入 x86 kt-demo

> 后续说明：Stage 7A 已在此报告的基础上接入 host file/fd 前端和 kt-demo 的
> per-process ramfs；本报告中“FS/VFS/fd 未启用”的限制对应当前 Stage 6 时点，
> 最新状态见 [stage7a-host-fs.md](stage7a-host-fs.md)。

Stage 6 的目标是让库运行在真实 x86_64 宿主上：kt-demo 提供 trap frame、current
task、per-process root、用户拷贝、console 和架构入口，库负责 syscall 号翻译与
Linux syscall 语义。FS/FD/IO、native mm、native task core 和网络仍然关闭。

## 构建接入

kt-demo 的 [Makefile](../../Makefile) 直接编译库的 active 源文件（与
[`LIB_SOURCES`](../Makefile) 一致），并新增：

- `host/syscall_lab/include` 是宿主的架构/基础类型适配头目录；
- `-Isyscall-lab/vendor/avatar-next/include` 和 `.../kernel` 提供库的 ABI 与
  Linux internal 头；
- `-DSYSCALL_LAB_MAX_CPUS=$(SMP)` 让 syscall trace ring 与实际 CPU 数一致。

宿主适配头：

- `host/syscall_lab/include/types.h`：基础类型来自 kt-demo 的 `kt.h`；
- `host/syscall_lab/include/exception.h`：按 `ARCH_X86_64` 引入架构 trap frame；
- `host/syscall_lab/include/arch/x86_64/exception.h`：直接复用
  `host/include/trap.h` 的 `struct trap_frame`，并定义库需要的 `trap_frame_t`。
  因此 kt-demo 的 `user.S` 构造的帧无需复制或重新打包。

## 宿主实现

实现位于 [`host/user_mode.c`](../../host/user_mode.c)：

- `user_mode_init()` 末尾注册 memory/system/task/log 四组 host ops；
- `user_syscall_dispatch(struct trap_frame *)` 改为调用
  `syscall_handler(frame)`，原来的临时 switch 删除；
- memory ops 通过 `km_pgtable_walk()` 逐页取 PA，并在拷贝前检查
  `.attrs.user` 与读/写权限；非 user 页、未映射页或权限不足返回 `-EFAULT`；
  支持跨页 `copy_from_user`/`copy_to_user`、字符串拷贝和 range 检查；
- system ops 使用 `kt_time_now_ns()`、`kt_port_this_cpu()` 和
  `KT_CONFIG_SMP_CPUS`；
- task ops 使用当前 kt task 的 `id` 作为 pid/tid，进程数按已映射用户进程统计；
  FS base 保存在 `user_mode_process` 并写 IA32_FS_BASE；exit 调
  `kt_task_exit()`，yield 调 `kt_sched_yield()` 并保留 demo 的 yield 计数；
- log ops 的 `vprintf` 走 `console_vprintf()`，length-bounded raw write 走新增的
  `console_write_n()`。Linux `write` 在 FS 关闭时的宿主 console 路径因此可用。

库侧配合改动：

- `syscall_host_task_ops.set_current_fs_base` 改为返回 `int`；
  `arch_prctl(ARCH_SET_FS)` 会把宿主的 `-EINVAL` 原样返回。此前 void setter
  无法表达地址校验失败；
- 实际写 MSR 仍由宿主执行，库内不直接写寄存器。

另外两个 kt-demo 构建修正：

- 用户 C 程序增加 `-mno-mmx -mno-sse -mno-sse2 -mno-80387`。用户态没有 FPU/
  SSE 上下文，GCC 对局部结构体初始化会生成 `pcmpeqd`/`movaps`，在 ring3 直接
  `#UD`；该问题由新加入的 `clock_gettime` 测试暴露；
- `build/user-demo.elf` 显式依赖 Makefile，避免只改 CFLAGS 时继续使用旧 ELF；
- 用户测试的裸汇编程序改用 `exit_group(231)`，C 用户测试继续使用 `exit(60)`，
  两条退出路径都覆盖。

## 已验证 syscall 集合

当前库的 host-backed 最小集合：

- `getpid` / `gettid` / identity host ops；
- `sched_yield`；
- `exit` / `exit_group`；
- `write(fd 1/2)` 到宿主 console；
- `clock_gettime(CLOCK_MONOTONIC)`；
- `arch_prctl(ARCH_SET_FS/ARCH_GET_FS)`；
- 错误路径：未知 syscall 和关闭的 FS/网络 syscall 返回 `-ENOSYS`，坏 fd 返回
  `-EBADF`，坏用户指针返回 `-EFAULT`。

kt-demo 的 ring3 用户测试现在额外断言：

- `getpid() > 0` 且 `getpid() == gettid()`；
- `clock_gettime` 返回成功、纳秒字段在合法范围；
- `write(3, ...)` 返回 `-EBADF`；
- `write(1, (void *)0x1000, 4)` 返回 `-EFAULT`。0x1000 在用户根表中是内核
  低地址映射（`.user == 0`），因此同时验证了 user 权限检查，而不是只验证未映射
  地址；
- 未知 syscall 9999 返回 `-ENOSYS`；`read`（FS 关闭）和 `socket`（网络关闭）
  也返回 `-ENOSYS`；
- 正常 console write 返回请求的字节数；
- `arch_prctl(ARCH_SET_FS, USER_TASK_SIZE)` 返回 `-EINVAL`，且此前设置的 FS base
  保持不变。

## 运行结果

```sh
cd /home/ajax/Desktop/Project/Kernel/task_lab_demo/kt-demo
make clean
make SMP=4
make run SMP=4
```

SMP=1、4、8 均通过。关键输出（4 CPU）：

```text
kt-demo: hello from user mode (write/exit_group)
kt-demo: user raw CPL3/syscall PASS
[syscall] Unknown syscall: 9999
[syscall] Unknown syscall: 63
kt-demo: hello from static PIE (RELATIVE reloc + BSS)
kt-demo: syscall identity/time/EFAULT/ENOSYS PASS
kt-demo: FS base/TLS path PASS
...
kt-demo: user static PIE PASS
kt-demo: user multi-task PASS (user-switches=... yields=8)
kt-demo: user mode PASS
kt-demo: PASS
[host] kt-demo passed under QEMU
```

`[syscall] Unknown syscall` 是用户测试故意触发的负向日志，同时也证明 host log
`vprintf` 路径生效；`63` 是 x86 `read(0)` 翻译成库内 canonical syscall 号后的打印
值。`user multi-task` 的 `yields=8` 保持固定，`user-switches` 随定时抢占波动。

库自身的独立验证仍然通过：

```text
fake host smoke: PASS (60 checks, 0 failures)
missing include paths: 0
headers behind disabled modules: 0
```

## 这个阶段仍然不提供

- 只有上述最小 syscall 集合；FS/VFS/fd、pipe/tty/poll/epoll、网络、signal、futex、
  wait、clone/fork/exec、brk/mmap 都仍关闭并返回 `-ENOSYS`；
- `sysinfo` 的 total/free page 尚未由 kt-demo memory ops 提供（当前返回 0）；
  `getrusage` 的 host CPU time、`syscall_latency`、reboot/shutdown 和 trace
  `vformat` 也还没有注册；
- 用户异常仍直接进入 `exception_fatal()`；syscall 参数拷贝已有页表检查，但没有
  用户 #PF 修复/exception-table fixup；
- 用户任务仍 pin 在 CPU0，TSS 和 SYSCALL 内核栈仍是 CPU0 全局状态；没有
  swapgs、FPU/SIMD 上下文、NX、SMEP/SMAP 或用户进程隔离的完整实现；
- x86 syscall 号翻译仍保留在 `syscall.c` 内，公共 header 仍间接包含
  `syscall_internal.h`，`TASK_INFRA_TEST` 仍在 `NATIVE_TASK` 条件下。

下一阶段（Stage 7）需要先定义 host fd/文件接口，再用 console/ramfs 恢复
`openat/read/write/close/fstat/lseek` 等 FS case，然后逐步扩展 pipe/tty/poll。
