# Stage 4C：日志/控制台与 C 运行时边界

Stage 4B 之后剩下 11 个缺失 include：8 个架构/ABI 头，以及 `arg.h`、`klog.h`、
`string.h` 三个基础运行库头。Stage 4C 处理后者，host-backed active core 不再直接
依赖 avatar-next 的日志子系统或某个特定 include 目录里的 C 运行时头。

## 新增内容

### 1. 宿主日志/控制台 port

`include/syscall_host.h` 增加 `struct syscall_host_log_ops`：

- `vprintf(level, module, fmt, va_list)`：格式化日志；
- `vformat(buf, size, fmt, va_list)`：可选的 C99 `snprintf` 语义格式化，供
  syscall trace renderer 使用；
- `write(buf, len)`：原始控制台/日志输出，供私有 `SYS_WRITE` ABI 使用。

实现位于
[`kernel/linux/syscall_host_log.c`](../vendor/avatar-next/kernel/linux/syscall_host_log.c)，
通过 `syscall_lab_set_log_ops()` 注册。

行为：

- 未注册 `vprintf`：格式化日志是空操作；
- 未注册 `vformat`：`syscall_lab_log_format()` 清空缓冲区并返回 `-1`，trace
  renderer 因此输出空文本，不影响 syscall 分发；
- 未注册 `write`：`syscall_lab_log_write()` 返回 `-ENOSYS`，私有 `SYS_WRITE`
  不会伪装成功；
- 库内不再解析 `klog.h`、不再声明/调用 `my_vsnprintf()`，也不再引用
  `g_log_level` / `g_log_module_mask` / `klog_cpu_id` / `kprintf`。

### 2. 库内日志兼容层

新增
[`include/syscall_lab_log.h`](../vendor/avatar-next/include/syscall_lab_log.h)：

- 定义 `SYSCALL_LAB_LOG_LEVEL`（0 none / 1 error / 2 warn / 3 info / 4 debug /
  5 trace），默认 3，可在编译参数覆盖；
- 保留 avatar-next 的模块位号（`LOG_MODULE_SYSCALL` 等）；
- 提供 active syscall 代码使用的 `KLOG_INFO`、`KLOG_SYSCALL`、
  `KLOG_WARN_ONCE`、`KLOG_MODULE_DEBUG` 等宏，统一转发到 host log ops；
- `_ONCE` 宏仍保持每个调用点一次的状态语义。

`syscall_trace.c` 的 `trace_snprintf()` 改为调用 host 的 `syscall_lab_log_format()`
（`vformat`），dump 用 `KLOG_MODULE_DEBUG` 走 `vprintf`，不再需要
`my_vsnprintf`。

### 3. 编译器 va_list 与 C 运行时契约

- [`include/syscall_lab_arg.h`](../vendor/avatar-next/include/syscall_lab_arg.h)：
  GCC/Clang 的 `__builtin_va_list` 兼容层，独立于宿主 include 目录；
- [`include/syscall_lab_string.h`](../vendor/avatar-next/include/syscall_lab_string.h)：
  库使用的 host C 运行时契约：`memcpy`、`memset`、`strlen`。

kt-demo 的 `host/lib/string.c` 已经提供这三个符号，因此 Stage 6 接入时不需要再
复制实现到 syscall 库；`string.h` 的声明归属由库内的 `syscall_lab_string.h` 明确。

active 文件不再 include `arg.h`、`klog.h`、`string.h`。原 `klog.h`/`string.h`
仍存在于原始 core/FS 代码中（由 native 模式保留），没有删除。

## 审计结果

```sh
make audit
```

```text
module flags: NATIVE_TASK=0 FS=0 MM=0 NET=0 PROC_CREATE=0 EXEC=0
active source files: 24 (disabled by flags: 43)
resolved include paths: 12
missing include paths: 8
headers behind disabled modules: 0
```

| 阶段 | active files | missing include | disabled-module deps |
|---|---:|---:|---:|
| Stage 0 | 57 | 53 | 0 |
| Stage 1 | 29 | 37 | 5 |
| Stage 2 | 25 | 29 | 0 |
| Stage 3 | 25 | 23 | 0 |
| Stage 4A | 26 | 19 | 0 |
| Stage 4B | 20 | 11 | 0 |
| Stage 4C | 24 | 8 | 0 |

剩余 8 个都是架构/ABI host 头：

```text
types.h
arch.h
exception.h
asm.h
arch/aarch64/exception.h
arch/riscv64/exception.h
arch/x86_64/exception.h
arch/riscv64/satp_utils.h
```

这些属于 kt-demo/Stage 5-6 的架构 port（类型、trap frame、汇编宏），不是 kernel
策略库应该自己实现的日志/任务语义。

## 编译/符号验证

对 host active C 文件使用 avatar-next 通用头临时提供 arch 头，执行：

```sh
gcc -c -ffreestanding -fno-builtin -fno-tree-loop-distribute-patterns \
    -Werror ... $src
```

全部通过。合并对象后未解析符号只剩：

```text
memcpy
memset
strlen
```

也就是 host C runtime 契约里的三个符号。日志/格式化/任务/core 符号都已经在库内
闭环；Stage 6 的 kt-demo 正好已经有这三个函数的实现。

另外用 `SYSCALL_LAB_ENABLE_NATIVE_TASK=1`、`LOG_LEVEL=4` 编译了
`syscall.c`、`syscall_trace.c` 和原始 core 文件，确认 native 模式仍能通过
`-Werror`；native 模式下的日志/字符串 include 仍走 avatar-next 的原始头。

## 下一步 Stage 5

- 提供 standalone build（库源文件清单、host 头搜索路径、feature flags）；
- 提供 host arch header 契约和最小 fake host；
- fake host 实现 memory/system/task/log/string，跑
  `getpid`/`yield`/`exit`/`getcpu`/`clock_gettime`/错误码 smoke test；
- 清理私有 ABI 和 `TASK_INFRA_TEST` 条件入口。

完整 process/signal/futex 策略仍按 roadmap 留到 Stage 8；Stage 5 的最小库不包含
它们。
