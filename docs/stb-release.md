# STB 单头发布（0.2.1）

`syscall-lab` 现在同时保持两条发布路径：

1. **modular**：`vendor/avatar-next/` + Makefile，适合继续开发、跑 fake host
   smoke 和后续 native 模块；
2. **STB 单头**：`dist/syscall_lab.h`，由 `tools/amalgamate.py` 从 modular 源码
   生成，面向宿主直接集成。

0.2.0 包含 Stage 10A：file ops 从 27 增加到 38，新增
readlinkat/mknodat/chmod/chown/utimensat/statfs/linkat/symlinkat 等 11 个
函数指针，并恢复 17 个文件元数据/链接/statfs syscall。详见
[stage10a-file-metadata.md](stage10a-file-metadata.md)。

0.2.1 将宿主 signal host ops 需要的 Linux 信号常量提升为公开 ABI：
`SYSCALL_LAB_NSIG`、`SYSCALL_LAB_SIG_*`、`SYSCALL_LAB_SIG_DFL` 和
`SYSCALL_LAB_SIG_IGN`。这修复了宿主只能依赖库内部 `linux/signal.h` 的
问题；kt-demo 集成时不再包含该私有头。

## 生成

```sh
make single-header
# single header: OK (version 0.2.1, 7 public headers, 7 private headers, 10 sources -> dist/syscall_lab.h)
```

生成器：

- 用 C 预处理器 `-M` 发现开启全部 host-mode 功能（FS/PROC_CREATE/EXEC/NET）
  时实际包含的头文件；
- 公共头：从 `vendor/avatar-next/include/syscall_lab.h` 可达的头文件；
- 实现头：`syscall_trace.h`、`syscall_host_fs.h`、`syscall_host_net.h`、
  `linux/signal.h`、`fs/kernel_stat.h`、`syscall_lab_log.h`、
  `syscall_lab_string.h`；
- 源文件：modular 的 10 个 host-mode 源；
- 所有 `#include` 被替换成显式合并内容；宿主 shim（types/arch/exception/trap）
  由 `tools/stb_prelude.h` 的默认 x86_64 prelude 取代；
- `syscall_lab_config.h` 固定在公共部分最前面，避免
  `SYSCALL_LAB_ENABLE_NATIVE_TASK` 在配置前被使用；
- 每个源文件末尾对其定义的源局部宏做 `#undef`，避免跨越源文件泄漏；
- 生成时检查跨文件 static 符号碰撞和残留 `#include`。

## 单头结构

```text
preamble（版本、STB 用法、host 需求、MIT license）
#ifndef SYSCALL_LAB_SINGLE_HEADER_H
  SYSCALL_LAB_STB / SYSCALL_LAB_VERSION_*
  x86_64 prelude（types、trap_frame_t、SYSCALL_LAB_HOST_SHIM 分支）
  syscall_lab_config.h + host-backed-only guard
  public headers（syscall_abi、syscall_host、syscall_internal、syscall.h ...）
  #ifdef SYSCALL_LAB_IMPLEMENTATION
    implementation helpers
    10 个 implementation sources
    #if SYSCALL_LAB_PROVIDE_STRING
      freestanding memcpy/memset/strlen
    #endif
  #endif
#endif
```

## 使用

```c
/* 恰好一个翻译单元 */
#define SYSCALL_LAB_IMPLEMENTATION
#include "syscall_lab.h"

/* 其它翻译单元 */
#include "syscall_lab.h"
```

默认提供 x86_64 的 `trap_frame_t` 和基本类型。宿主要提供并注册
`syscall_host.h` 中的 ops；对于最小 bring-up，至少需要：

- memory：copy/range；
- system：`monotonic_ns`、`uptime_ms`、`current_cpu`；
- task：identity、`current_is_user_process`、exit/信号/等待等按功能需要；
- file/net：按 FS/网络功能需要；
- log：可选。

入口是 `syscall_handler(trap_frame_t *)`，由宿主的 syscall entry 填充
`rax/rdi/rsi/rdx/r10/r8/r9/rip/rsp` 等字段后调用；返回值写回 `rax`。
trap frame 字段与 kt-demo/fake-host 当前使用的 x86_64 布局一致。

### 自定义类型/ABI

定义 `SYSCALL_LAB_HOST_SHIM` 后，默认 prelude 不再定义类型和
`trap_frame_t`；宿主必须在包含单头前提供这些定义以及 `ARCH_X86_64`。
当前只支持 x86_64。

### 自带字符串运行时

默认 `SYSCALL_LAB_PROVIDE_STRING=0`，宿主提供 `memcpy/memset/strlen`。
在实现翻译单元设置 `SYSCALL_LAB_PROVIDE_STRING=1` 后，单头末尾会提供
这三个函数的简单 freestanding 实现；配合 `-nostdlib` 可独立链接。
使用该模式时建议编译参数带
`-fno-builtin -fno-tree-loop-distribute-patterns`，避免编译器把循环又转换成
`memcpy/memset/strlen`。

## 检查

```sh
make check-single-header
# single-header check: OK (dist/syscall_lab.h)
```

`tests/check_single_header.py`：

- 用 `-nostdinc -ffreestanding -fno-builtin -nostdlib` 编译；
- `tests/stb_check/impl.c` 定义 `SYSCALL_LAB_IMPLEMENTATION` 并注册最小
  host ops；
- `tests/stb_check/decl_probe.c` 在两个重复包含的声明 TU 中验证头文件保护；
- 使用 `entry.S` 建立正确栈对齐后实际运行 `getpid`、`getuid`、`uname`、`statfs`；
- 不注册 linkat op，验证 `link` 的 EPERM 回退仍然有效；
- 全部 4 个 host-mode 功能门（FS、PROC_CREATE、EXEC、NET）打开，覆盖所有
  host-mode 源/头文件；
- 选项 `SYSCALL_LAB_PROVIDE_STRING=1` 验证自带字符串实现。

`make test-all` 还会运行 modular fake-host smoke 和 `make audit`。0.2.0 的
fake-host smoke 为 239 项；Stage 10A 新增的 11 个 file ops 在该 smoke 中
有覆盖，STB 单头则编译包含这些实现。

当前覆盖（0.2.0，全功能宏 + host ops 全实现）：169 个 raw 翻译、127 个
handler 路径；默认 STB 功能门 107 个；21 个固定 ENOSYS handler、21 个显式桩。

## 版本与发布

- `VERSION`：当前 `0.2.1`；生成器把版本写入单头的
  `SYSCALL_LAB_VERSION_*`；
- `dist/syscall_lab.h`：提交在仓库中的可分发单头；
- modular 源码改动后必须重新运行 `make single-header`；
- 下一次发布只需更新 `VERSION`、重新生成并更新本文件/版本 tag。

## 限制

- 0.2.1 单头为 **x86_64 宿主**且只包含 host-backed 模式；
- `NATIVE_TASK`、`NATIVE_FS`、`NATIVE_NET`、`MM` 为 1 会编译期报错，因为
  native avatar-next 模块不包含在单头中；
- `PROC_CREATE`/`EXEC`/`NET` 可通过功能宏开启，且默认关闭；`FS` 默认开启；
- host ops 当前有 106 个契约函数（Stage 10A 后），具体缺口和历史快照见
  [syscall-inventory-dependencies.md](syscall-inventory-dependencies.md)；
  Stage 10A 新接口语义见 [stage10a-file-metadata.md](stage10a-file-metadata.md)；
- 默认 x86_64 trap frame/ABI 与 kt-demo 布局一致；不同 trap frame 的宿主应
  使用 `SYSCALL_LAB_HOST_SHIM` 或适配入口。

## 许可

MIT，见根目录 [LICENSE](../LICENSE) 和单头 preamble。
