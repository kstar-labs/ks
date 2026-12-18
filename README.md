# syscall-lab — 独立 Linux syscall ABI 库

这是从 `task_lab_demo/kt-demo/syscall-lab` 复制并独立出来的 syscall 库工程。
库负责 Linux syscall 号翻译、分发、用户指针检查、errno 处理以及 host port
边界；具体进程、地址空间、文件系统和网络对象由宿主实现。

当前发布：**0.1.0**。源码与历史阶段日志保留在 `vendor/avatar-next/` 和
`docs/`；`kt-demo` 集成时期的说明保留在
[README.kt-demo-history.md](README.kt-demo-history.md)。

## 目录

```text
vendor/avatar-next/   syscall 库源码与公开头（modular source of truth）
tests/fake_host/      x86_64 fake host 与 179 项 smoke test
tests/stb_check/      STB 单头的最小 freestanding host 与运行检查
tools/check_missing.py  依赖/头文件审计
tools/amalgamate.py     STB 单头生成器
dist/syscall_lab.h      发布的 STB 单头（已生成，可提交）
docs/                  历史阶段报告与依赖梳理
```

## 模块化构建

需要 C11 编译器和 Python 3（只用于审计/STB 生成）。x86_64 fake host：

```sh
make                  # 构建 build/libsyscall.a 并运行 fake-host smoke
make lib              # 只构建 libsyscall.a
make test             # 运行 179 项 fake-host smoke
make audit            # include/模块依赖审计
make single-header    # 生成 dist/syscall_lab.h
make check-single-header  # 编译、链接并运行 STB 单头最小 host
make test-all         # check-single-header + smoke + audit
```

当前验证基线：

```text
fake host smoke: PASS (179 checks, 0 failures)
active source files: 28 (excluded by flags/arch: 45)
resolved include paths: 19
host-resolved include paths: 5
missing include paths: 0
headers behind disabled modules: 0
```

## STB 单头用法

`dist/syscall_lab.h` 是 STB 风格单头：在恰好一个翻译单元中定义
`SYSCALL_LAB_IMPLEMENTATION`，其它翻译单元只包含头文件。

```c
/* host.c：恰好一次 */
#define SYSCALL_LAB_IMPLEMENTATION
#include "syscall_lab.h"

/* other.c */
#include "syscall_lab.h"
```

单头默认提供 x86_64 的 `uint*_t/int*_t/size_t/bool` 类型和
`trap_frame_t`，并暴露 `syscall_handler(trap_frame_t *)`、6 组 host ops
以及 Linux ABI 结构/常量。版本由 `SYSCALL_LAB_VERSION_{MAJOR,MINOR,PATCH}`
和 `SYSCALL_LAB_VERSION_STRING` 提供。

### host 需要做的事

1. 在启动阶段注册 host ops：
   `syscall_lab_set_memory_ops()`、`syscall_lab_set_system_ops()`、
   `syscall_lab_set_task_ops()`、`syscall_lab_set_log_ops()`，需要文件和网络
   时再注册 file/net ops；
2. 在 syscall 入口构造 `trap_frame_t` 并调用 `syscall_handler(&frame)`；
3. 退出、clone、wait、exec、signal、futex 等 syscall 通过 task ops 回调宿主；
4. 文件/网络 syscall 通过 file/net ops 回调宿主，库不直接持有 VFS 或 socket。

`syscall_host.h` 的契约共 95 个函数指针（memory 15、system 8、log 3、
task 27、file 27、net 15）；未注册的 op 对应的 syscall 返回 `-ENOSYS`。
`kt-demo` 当前注册 85 个，缺失项和影响见
[docs/syscall-inventory-dependencies.md](docs/syscall-inventory-dependencies.md)。

### 高级选项

- `SYSCALL_LAB_HOST_SHIM`：在包含头文件前定义，表示宿主自己提供类型、
  `ARCH_X86_64` 和 `trap_frame_t`；此时默认 x86_64 prelude 不生效。
- `SYSCALL_LAB_PROVIDE_STRING=1`：在实现翻译单元启用库自带的
  `memcpy/memset/strlen`，使用 `-nostdlib` 时可不依赖宿主 libc。默认 0，
  由宿主提供。
- 单头的默认 x86_64 支持；AArch64/RISC-V 的 native ABI 目录仍保留在
  modular 源码中，但不在 0.1.0 STB 单头内。

### 功能门

`SYSCALL_LAB_ENABLE_FS` 默认为 1；`PROC_CREATE`、`EXEC`、`NET` 默认为 0。
可以在包含单头前定义：

```c
#define SYSCALL_LAB_ENABLE_PROC_CREATE 1
#define SYSCALL_LAB_ENABLE_EXEC 1
#define SYSCALL_LAB_ENABLE_NET 1
#define SYSCALL_LAB_IMPLEMENTATION
#include "syscall_lab.h"
```

依赖关系：`NET` 需要 `FS`，`PROC_CREATE`/`EXEC` 需要 `FS`。STB 单头只支持
host-backed 模式；`NATIVE_TASK`/`NATIVE_FS`/`NATIVE_NET`/`MM` 为 1 会触发
编译期错误。native 原始实现仍保留在 modular 源码和 `ROADMAP.md` 中。

## STB 单头检查

`make check-single-header` 会用 `-nostdinc -ffreestanding -nostdlib` 编译
单头，注册最小 host ops，并实际运行 `getpid`、`getuid`、`uname` 三个
syscall；它同时验证第二个翻译单元可以重复包含头文件且不产生定义冲突。

生成器/检查器：

- [tools/amalgamate.py](tools/amalgamate.py)
- [tests/check_single_header.py](tests/check_single_header.py)
- [docs/stb-release.md](docs/stb-release.md)

## 依赖边界

库本身只依赖：

- `syscall_host.h` 的 host ops 和 signal state/policy 结构；
- 架构 ABI shim、基本类型和 `trap_frame_t`；
- 可选的 `memcpy/memset/strlen`。

库不依赖 kt、km、lwext4 或具体调度器。demo/真实宿主提供的 memory、task、
file、net ops 才是这些后端的接入点。完整的 syscall 覆盖、host ops 缺口和
迁移建议见 [docs/syscall-inventory-dependencies.md](docs/syscall-inventory-dependencies.md)。

## 历史与限制

- 这是从 kt-demo 独立出的工程；历史阶段日志和 Stage 7–9I 集成报告保留在
  `docs/`，其中会提到 kt-demo、km、lwext4 等宿主实现。阶段汇总见
  [docs/final-status.md](docs/final-status.md)；
- 单头默认支持 x86_64 host-backed；未包含 native avatar-next core/fs/net；
- 库的 syscall 语义仍有已知边界（如不完整的 setuid/groups、无 COW、无真实
  网络栈等），详见依赖梳理文档和 `ROADMAP.md`。

## 许可

MIT，见 [LICENSE](LICENSE)。版本号见 [VERSION](VERSION)。
