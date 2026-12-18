# Stage 5：standalone 构建与 fake host smoke test

Stage 5 的目标是证明 syscall 库能在不依赖 avatar-next 内核源码树的情况下独立构建，
并用宿主提供的 trap frame 和 host ops 驱动真实的 syscall 分发路径。

## 构建结果

```sh
make lib     # -> build/libsyscall.a
make test    # -> build/syscall-smoke，运行 fake host smoke test
make audit   # 使用 x86_64 + fake host include 检查依赖
make         # 等价于 all -> test
```

fake host smoke test 结果：

```text
fake host smoke: start
[syscall] Unknown syscall: 9999
fake host smoke: PASS (60 checks, 0 failures)
```

`[syscall] Unknown syscall: 9999` 是负向用例预期触发的日志，同时验证了 host log
`vprintf` 路径；不是失败。

## 库源文件清单

Makefile 中的 `LIB_SOURCES` 是当前最小库的源文件清单：

- `kernel/linux/syscall.c`
- `kernel/linux/syscall_trace.c`
- `kernel/linux/syscall_host_memory.c`
- `kernel/linux/syscall_host_system.c`
- `kernel/linux/syscall_host_task.c`
- `kernel/linux/syscall_host_core.c`
- `kernel/linux/syscall_host_log.c`
- `kernel/linux/mm/pmap_compat.c`

native `kernel/linux/core`、fs、io、mm/brk、mm/mmap、net、exec 均由 feature gate
保留，不在该清单中。`boot/x86_64/syscall_wrapper.S` 是真实宿主的架构入口，Stage 5
的 C smoke test 不执行它；Stage 6 由 kt-demo 的架构入口提供。

## fake host 架构契约

[`tests/fake_host/include`](../tests/fake_host/include) 提供 x86_64 宿主头：

- `types.h`：基础类型和宏；
- `arch.h`：`ARCH_X86_64/ARCH_AARCH64/ARCH_RISCV64` 选择；
- `exception.h` + `arch/x86_64/exception.h`：`trap_frame_t`；
- `asm.h`：汇编入口宏；当前 C smoke test 不组装入口，只保持头契约完整。

真实宿主（kt-demo）提供自己的这些头。fake host 的 `arch.h` 当前只支持 x86_64。

## fake host ops

[`tests/fake_host/fake_host.c`](../tests/fake_host/fake_host.c) 实现四组 host ops：

- memory：一块 4 KiB 用户内存 arena，带边界检查的 user copy，以及内存统计；
- system：固定 monotonic 时间、uptime、CPU 0、syscall latency 回调；
- task：固定身份、7 个进程、TLS base、CPU time、yield 计数、exit 捕获；
- log：host `vprintf`、可选 `vformat`、控制台 raw write 捕获。

[`tests/fake_host/platform.c`](../tests/fake_host/platform.c) 用宿主机 libc 提供 stdout、
`vsnprintf` 和 setjmp/longjmp 的 exit 模拟；因此 `fake_host.c` 本身可以保持
`-nostdinc`，不会把宿主机 C 头漏进库。

## 新增/调整的库行为

### 1. Linux write console 宿主路径

FS 关闭时，`syscall.c` 对 Linux `write` 增加 host console 路径：

- fd 1/2 通过 `syscall_lab_log_write()` 输出；
- 其他 fd 返回 `-EBADF`；
- 用户指针经 `copy_from_user_bytes()`，坏指针返回 `-EFAULT`；
- host 未注册 raw write 时返回 `-ENOSYS`。

### 2. TLS 更新归宿主 task op

`arch_prctl(ARCH_SET_FS)` 不再直接执行 `wrmsr`，只调用
`syscall_lab_set_current_fs_base()`。真实宿主负责写 IA32_FS_BASE / 上下文切换；
fake host 在用户态可以安全测试 SET/GET。

### 3. 私有 ABI 默认关闭

`SYSCALL_LAB_ENABLE_AVATAR_ABI` 默认 0，私有 `SYS_*` 号段不再进入主 switch。
原始私有实现仍留在条件块里，Linux syscall 号仍按原路径分发。

### 4. 公共 convenience header

[`include/syscall_lab.h`](../vendor/avatar-next/include/syscall_lab.h) 统一引入：
host ops、`trap_frame` ABI 访问器、canonical syscall 号/errno（当前由
`linux/syscall_internal.h` 提供）、feature gates 和 `syscall_handler()`。

## smoke test 覆盖

fake host 共 **60 checks**：

- identity：`getpid/gettid/getppid/getuid/geteuid/getgid/getegid`；
- `sched_yield`；
- Linux `write` 到 stdout/stderr、零长度、`EBADF`、`EFAULT`；
- `clock_gettime`（MONOTONIC）、`sysinfo`、`getcpu`；
- `getrusage(RUSAGE_SELF)` 的 host CPU time 与错误参数；
- `uname`（坏指针 EFAULT）；
- `arch_prctl(ARCH_SET_FS/ARCH_GET_FS)`、错误 code、坏指针；
- `futex` 和未知 syscall 的 `-ENOSYS`；
- host syscall-latency 回调；
- host log `vprintf`；
- syscall trace renderer 的 host `vformat`；
- `exit` / `exit_group` 通过 setjmp/longjmp 捕获 exit status。

另外验证了：

- 默认 log level=3 的编译和测试通过；
- `SYSCALL_LAB_LOG_LEVEL=4`（debug/strace）编译并测试通过；
- `SYSCALL_LAB_ENABLE_AVATAR_ABI=1` 编译并测试通过；
- `SYSCALL_LAB_ENABLE_NATIVE_TASK=1`、FS/MM/NET/EXEC 关闭时，原始
  `syscall.c`/core 文件仍能通过 `-Werror` 编译。

## 审计

`make audit` 现在按目标架构和 host include 解析：

```text
module flags: AVATAR_ABI=0 NATIVE_TASK=0 FS=0 MM=0 NET=0 PROC_CREATE=0 EXEC=0
arch: ARCH_X86_64=1 ARCH_AARCH64=0 ARCH_RISCV64=0
host include dirs: .../tests/fake_host/include
active source files: 23 (excluded by flags/arch: 45)
resolved include paths: 15
host-resolved include paths: 5
missing include paths: 0
headers behind disabled modules: 0
```

5 个 host-resolved 头是 `types.h`、`arch.h`、`exception.h`、
`arch/x86_64/exception.h`、`asm.h`。AArch64/RISC-V ABI 头按目标架构排除；把
`--arch` 换成其它架构时，需要提供对应宿主的 trap frame/arch 头。

## 仍未在本阶段处理

- x86 syscall 号翻译表仍在 `syscall.c` 内，未单独搬到 arch adapter 文件；
- `TASK_INFRA_TEST` 的私有测试入口仍保留在 `NATIVE_TASK` 条件下，不在 host 库中；
- fake host 只有 x86_64，且未构建/执行 `boot/x86_64/syscall_wrapper.S`；
- 完整 signal/futex/process 策略仍关闭，按 Stage 8 接回；
- Stage 6 已把 kt-demo 的 trap frame、per-process root/quota、用户 copy、console、
  kt current task 映射到 host ops，并替换 `host/user_mode.c` 中的临时用户 syscall
  dispatch，见 [stage6-kt-demo-host.md](stage6-kt-demo-host.md)。

Stage 5 的独立构建和 smoke test 已经形成；Stage 6 的 x86 `kt-demo` 首个宿主接入
也已完成。
