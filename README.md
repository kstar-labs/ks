# ks — 独立 Linux syscall ABI 库

这是从 kt-demo 的 syscall-lab 独立出来的 ks 库工程，当前独立目录是 `ks-lab`。
库负责 Linux syscall 号翻译、分发、用户指针检查、errno 处理以及 host port
边界；具体进程、地址空间、文件系统和网络对象由宿主实现。

当前发布：**0.3.0**。源码在 `include/`、`src/`，native net 参考代码在 `net/`；`kt-demo`
集成时期说明和历史设计记录保留在 [README.kt-demo-history.md](README.kt-demo-history.md)
和 [ROADMAP.md](ROADMAP.md)。

## 目录

```text
include/              公开头文件（ks.h、ks_host.h、ABI shim、Linux ABI 类型）
src/                  syscall 实现、host ports、配置和 pmap_compat
net/                  native socket 参考代码，不参与构建
tests/fake_host/      x86_64 fake host 与 388 项 smoke test
tests/stb_check/      STB 单头的最小 freestanding host 与运行检查
tools/check_missing.py  依赖/头文件审计
tools/amalgamate.py     STB 单头生成器
dist/ks.h      发布的 STB 单头（已生成，可提交）
README.kt-demo-history.md  kt-demo 集成时期的历史说明
ROADMAP.md     历史设计与阶段记录
```

## 模块化构建

需要 C11 编译器和 Python 3（只用于审计/STB 生成）。基础类型来自并排的
`../ktypes/include/ktypes.h`；Makefile 默认设置
`KTYPES_INCLUDE=../ktypes/include`，可用同名 make 变量或环境变量覆盖。
模块化源码的公开头在 `include/`，内部头在 `src/`；Makefile 同时加入这两个
include 路径。x86_64 fake host：

```sh
make                  # 构建 build/libks.a 并运行 fake-host smoke
make lib              # 只构建 libks.a
make test             # 运行 388 项 fake-host smoke
make audit            # include/模块依赖审计
make single-header    # 生成 dist/ks.h
make check-single-header  # 编译、链接并运行 STB 单头最小 host
make test-all         # check-single-header + smoke + audit
```

当前验证基线：

```text
fake host smoke: PASS (388 checks, 0 failures)
active source files: 27 (excluded by flags/arch: 8)
resolved include paths: 19
host-resolved include paths: 4
missing include paths: 0
headers behind disabled modules: 0
```

## syscall 覆盖（0.3.0）

```text
x86_64 显式翻译 raw syscall                     169
全功能宏 + host ops 全实现时有 handler 路径    127
默认 STB 功能门（FS=1）有 handler 路径        107
handler 固定 ENOSYS                             21
显式桩                                          21
```

`169 = 127 + 21 + 21`。默认功能门比全功能少 20 个：socket 族 16 个 +
`clone/fork/vfork/execve` 4 个。Stage 10A 新增了 17 个文件元数据/链接/
`statfs` syscall 的 host 接口和 handler。

当前 mykernel 宿主在 FS/PROC_CREATE/EXEC 打开、NET 关闭时使用库的 host
handler 路径；其余 42 个是库侧固定 ENOSYS/显式桩，不是宿主能补的缺口。

0.2.1 将宿主需要的 Linux signal 常量提升为公开 ABI；0.3.0 将工程/单头/
实现宏和公开 API 统一改为 `ks` / `KS_*`：
`KS_NSIG`、`KS_SIG_*`、`KS_SIG_DFL` 和 `KS_SIG_IGN`，见
[include/ks_signal.h](include/ks_signal.h)。

## STB 单头用法

`dist/ks.h` 是 STB 风格单头：在恰好一个翻译单元中定义
`KS_IMPLEMENTATION`，其它翻译单元只包含头文件。

```c
/* host.c：恰好一次 */
#define KS_IMPLEMENTATION
#include "ks.h"

/* other.c */
#include "ks.h"
```

单头依赖 `ktypes.h` 提供 `uint*_t/int*_t/size_t/bool`、宽度限制和类型宏；
默认 prelude 提供 x86_64 的 `trap_frame_t`。库暴露
`ks_handler(trap_frame_t *)`、6 组 host ops 以及 Linux ABI 结构/常量。
版本由 `KS_VERSION_{MAJOR,MINOR,PATCH}` 和 `KS_VERSION_STRING` 提供。
使用单头时，ktypes 的 include 目录必须在编译器搜索路径中。

### host 需要做的事

1. 将 ktypes 的 `include` 目录加入编译搜索路径；
2. 在启动阶段注册 host ops：
   `ks_set_memory_ops()`、`ks_set_system_ops()`、
   `ks_set_task_ops()`、`ks_set_log_ops()`，需要文件和网络
   时再注册 file/net ops；
3. 在 syscall 入口构造 `trap_frame_t` 并调用 `ks_handler(&frame)`；
4. 退出、clone、wait、exec、signal、futex 等 syscall 通过 task ops 回调宿主；
5. 文件/网络 syscall 通过 file/net ops 回调宿主，库不直接持有 VFS 或 socket。

`ks_host.h` 的契约当前有 121 个函数指针（memory 17、system 8、log 3、
task 38、file 40、net 15）。独立库的 fake host 注册了 77/121（只实现
smoke 需要的 ops，未注册 net）。未注册的 op 对应的 syscall 通常返回
`-ENOSYS`，`link`/`linkat` 在缺少 linkat op 时返回 `-EPERM` 以保留
dropbear 回退。当前 mykernel 宿主注册 103/121（memory 17、system 7、
log 1、task 38、file 40；net 未注册）。

### 高级选项

- `KS_HOST_SHIM`：在包含头文件前定义，表示宿主自己提供 `ARCH_X86_64` 和
  `trap_frame_t`；基础类型仍由 ktypes 提供，默认 x86_64 trap-frame prelude
  不生效。
- `KS_PROVIDE_STRING=1`：在实现翻译单元启用库自带的
  `memcpy/memset/strlen`，使用 `-nostdlib` 时可不依赖宿主 libc。默认 0，
  由宿主提供。
- 单头的默认 x86_64 支持；AArch64/RISC-V 的 ABI 目录仍保留在
  modular 源码中，但不在 0.3.0 STB 单头内。

### 功能门

`KS_ENABLE_FS` 默认为 1；`KS_ENABLE_PROC_CREATE`、`KS_ENABLE_EXEC`、
`KS_ENABLE_NET` 默认为 0。
可以在包含单头前定义：

```c
#define KS_ENABLE_PROC_CREATE 1
#define KS_ENABLE_EXEC 1
#define KS_ENABLE_NET 1
#define KS_IMPLEMENTATION
#include "ks.h"
```

依赖关系：`NET` 需要 `FS`，`PROC_CREATE`/`EXEC` 需要 `FS`。ks 是
host-only 库：native 的 core/fs/io/mm/exec 实现已经移除，所有子系统都
通过 `ks_host_*_ops` 调用宿主；net native 代码暂时保留作为后续 host net
实现的参考，不参与构建。历史 stage 文档中的 native 说明仅作为设计记录。

## STB 单头检查

`make check-single-header` 会用 `-nostdinc -ffreestanding -nostdlib` 编译
单头，注册最小 host ops，并实际运行 `getpid`、`getuid`、`uname`、`statfs` 四个
syscall；它还验证没有 linkat host op 时 `link` 仍返回 `-EPERM`，以及第二个
翻译单元可以重复包含头文件且不产生定义冲突。

生成器/检查器：

- [tools/amalgamate.py](tools/amalgamate.py)
- [tests/check_single_header.py](tests/check_single_header.py)

## kt-demo 集成

`task_lab_demo/kt-demo` 已按 kpm workspace 的方式消费本工程：

- `kt-demo/vendor/kpm/ks/include/ks.h`：本工程 `dist/ks.h` 的 kpm vendor 副本；
- `kt-demo/ports/ks/include/ks_host.h`：设置 `KS_HOST_SHIM` 并提供
  arch/trap-frame；基础类型由 ktypes 提供；
- `kt-demo/ports/ks/ks_impl.c`：唯一定义 `KS_IMPLEMENTATION` 的 TU，打包成
  `build/libks.a`；
- `kt-demo/ports/ks/ks_ops.c`：kt-demo 对六组 `ks_host_*_ops` 的契约表与注册；
  kernel 侧后端在 `kt-demo/kernel/user/user_mode.c` 和
  `kt-demo/kernel/fs/host_fs.c`；
- 更新流程：先在本工程跑 `make test-all` 并提交，再到 kt-demo 执行
  `kpm sync --update`。不要直接改 kpm vendor 里的单头。旧 `syscall-lab`
  名字只保留在历史记录中。

## 依赖边界

库本身只依赖：

- `ktypes` 提供的基础类型、宽度限制和类型宏；
- `ks_host.h` 的 host ops 和 signal state/policy 结构；
- 架构 ABI shim 和 `trap_frame_t`；
- 可选的 `memcpy/memset/strlen`。

库不依赖 kt、km、lwext4 或具体调度器。宿主提供的 memory、task、file、
net ops 才是这些后端的接入点；host ops 的当前契约和注册计数见上文。

## 历史与限制

- 这是从 kt-demo 独立出的工程；`README.kt-demo-history.md` 和 `ROADMAP.md`
  保留为历史记录，其中会提到已被移除的 native 实现、kt-demo、km、lwext4
  等；历史阶段报告已经删除，旧文档中的链接可能失效；
- 单头默认支持 x86_64 host-only；native core/fs/io/mm/exec 已删除，net native 仅作参考保留；
- 库的 syscall 语义仍有已知边界（如不完整的 setuid/groups、无 COW、无真实
  网络栈等），详见历史记录和 `ROADMAP.md`。

## 许可

MIT，见 [LICENSE](LICENSE)。版本号见 [VERSION](VERSION)。
