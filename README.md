# ks-lab

`ks` 是 k* 内核库生态中的 Linux syscall ABI 库：负责 syscall 号翻译、分发、
用户指针检查、errno 处理、signal/futex 等 ABI 语义，以及通过 host ops 把具体
进程、地址空间、文件和网络对象留给宿主。每进程 Linux signal/task-policy 状态
类型由 `kproc` 提供，`ks` 用 `ks_host_*` 兼容宏复用。当前版本 **0.5.0**。

## 1. k* 库与 kpm

k* 是一组面向裸机内核的独立库，公共基础类型来自 `ktypes`：

| 库 | 作用 |
|---|---|
| `ktypes` | 固定宽度整数、地址类型、属性宏和基础工具宏，不依赖 libc |
| `kb` | 早期入口、boot info、debug、AP 启动、关机/复位 |
| `km` | 物理页分配、buddy/slab、页表/vmalloc、页缓存 |
| `kt` | 任务、调度器、锁、时间运行时 |
| `ks` | 本仓库；Linux syscall ABI 分发、用户指针检查、host port 边界 |
| `kproc` | Linux 每进程状态、fd 表、用户地址空间/ELF，以及 `ks_host_*` 状态类型定义 |

`kpm` 是 k* 的工作区/包管理器和轻量构建驱动：

- `kpackage.toml` 描述包版本、生成器、artifact、支持范围和依赖；
- `kpm.toml` 描述 workspace 和 target；`kpm.lock` 固定源码 commit、版本、产物哈希；
- `kpm sync` 生成并校验 `.kpm/vendor`；`kpm build` 编译；`kpm run` 运行；
- ks 发布 `include/ks.h` 单头；单头依赖 `ktypes` 和 `kproc`，并需要宿主实现 host ops。

依赖 `ktypes` 和 `kproc`。单头由 [tools/amalgamate.py](tools/amalgamate.py) 生成，
核心源码位于 `src/`。`kproc` 提供 `ks_host_signal_state`/`ks_host_task_policy`
等类型（真实类型为 `kproc_signal_state`/`kproc_task_policy`）；`ks.h` 因此需要
`ktypes.h` 和 `kproc.h` 两个头文件在 include 路径上。

## 2. 支持的平台

`ks` 是 host-only、架构/平台无关的库，`kpackage.toml` 声明
`arch = ["any"]`、`platform = ["any"]`。宿主提供架构 ABI 适配和全部操作系统
对象；ks 不直接操作页表、调度器、VFS 或 socket。

| 项目 | 说明 |
|---|---|
| 默认 ABI | x86_64 与 AArch64；STB 单头按编译器目标选择，并默认提供对应 `trap_frame_t` |
| 其他 ABI | `include/arch/riscv64/` 的 ABI shim 保留在模块化源码中，单头暂不声明支持 |
| 参考宿主 | x86_64 fake host smoke 与 AArch64 编译检查：`tests/fake_host/`；单头检查：`tests/stb_check/` |
| host ops | memory/system/log/task/file/net 六组；未注册的 op 对应 syscall 通常返回 `-ENOSYS` |
| 功能门 | `KS_ENABLE_FS` 默认 1；`KS_ENABLE_PROC_CREATE`、`KS_ENABLE_EXEC`、`KS_ENABLE_NET` 默认 0 |
| 历史参考 | `net/` 保留 native socket 参考代码，不参与构建 |

ks 是 host-only 库：native 的 core/fs/io/mm/exec 实现已移除，文件、进程和网络
语义通过 `include/ks_host.h` 的 host ops 回调宿主。库不依赖 `kt`、`km` 或
lwext4；它依赖 `kproc` 的 Linux 每进程状态类型，但不依赖 `kproc` 的实现代码。

## 3. API

公共头在 [include/](include/)，主入口是 [include/ks.h](include/ks.h)。

| 类别 | 主要接口 |
|---|---|
| syscall 分发 | `ks_handler(trap_frame_t *)`，按 ABI 解析 syscall 号并分发 |
| ABI 帧 | `ks_abi_nr`、`ks_abi_arg`、`ks_abi_ret`、`ks_abi_ip`、`ks_abi_user_sp`、`ks_abi_set_ret`、`ks_abi_reset_frame_for_exec` |
| host ops 注册 | `ks_set_memory_ops`、`ks_set_system_ops`、`ks_set_task_ops`、`ks_set_log_ops`、`ks_set_file_ops`、`ks_set_net_ops` |
| signal/futex | `ks_signal_state`、`ks_signal_mask_get/set`、`ks_signal_saved_mask_get/set`、`ks_send_signal`、`ks_futex_wait/wake` |
| 日志/辅助 | `ks_log_printf`、`ks_log_format`、`ks_current_*`、`ks_task_policy*`、`ks_syscall_latency` |
| 配置/版本 | `KS_ENABLE_*`、`KS_HOST_SHIM`、`KS_PROVIDE_STRING`、`KS_IMPLEMENTATION`、`KS_VERSION_*` |

宿主接入顺序：

```c
/* host.c：恰好一次 */
#define KS_IMPLEMENTATION
#include "ks.h"

/* 启动阶段 */
ks_set_memory_ops(&memory_ops);
ks_set_system_ops(&system_ops);
ks_set_task_ops(&task_ops);
ks_set_log_ops(&log_ops);
/* 按需注册 file/net ops */

/* syscall 入口 */
ks_handler(&frame);
```

host ops 的具体契约在 [include/ks_host.h](include/ks_host.h)；各架构的 ABI 结构在
`include/arch/`。单头模式下 `KTYPES_INCLUDE` 和 `KPROC_INCLUDE` 必须分别指向
`ktypes.h`、`kproc.h` 所在目录；构建模块化源码时 Makefile 默认使用
`../ktypes/include` 和 `../kproc/include`。

### kpm host contract

使用 kpm 时，memory/task/file/system/log 五组 host ops 的赋值表都由
`host_contract.toml` 生成，宿主不再手写 `struct ks_host_*_ops = { ... }` 这类表。
宿主只需要实现 `host/ks_host_ops.h` 中声明的固定符号：

- required 符号：没有 weak 默认实现，缺失时在链接期报 undefined reference；
- optional 符号：`kpm/ks_host_defaults.c` 提供 weak 默认实现；memory/task 使用
  kproc 默认，system/log 使用 no-op/error stub；
- 宿主定义同名 strong 符号即可覆盖 weak 默认；
- 生成的 `ks_host_ops_register()` 会一次性注册全部五组 ops。

file 组的 40 个字段目前都是 required；system/log 中只有 `syscall_latency`、
`vprintf`、`vformat` 有 weak 默认实现。仓库里的
`skills/ks-host-ops/SKILL.md` 和 `AGENTS.md` 给 AI coding 工具提供同一套读取
contract、实现固定符号、避免手改生成表和运行验证的流程说明。

## 4. 添加新平台与运行测试

### 添加新宿主/架构

1. 在 `include/arch/<arch>/ks_abi.h` 和宿主侧提供该架构的 `trap_frame_t`/ABI shim；
2. 实现 [include/ks_host.h](include/ks_host.h) 中需要的 host ops；
3. 在启动阶段注册 ops，并在 syscall 入口构造帧后调用 `ks_handler()`；
4. 按宿主能力设置 `KS_ENABLE_FS`、`KS_ENABLE_PROC_CREATE`、`KS_ENABLE_EXEC`、
   `KS_ENABLE_NET`；
5. 在 `tests/fake_host/` 增加 fake host 覆盖，并更新 `Makefile`/测试脚本；
6. 单头的 ABI prelude、功能门和 host shim 由 `tools/stb_prelude.h` 控制；
7. 更新 [kpackage.toml](kpackage.toml) 的支持范围（核心默认 `any`）。

`ks` 不实现自己的进程、文件或网络后端；Linux per-process 状态类型由 `kproc`
持有，具体对象和调度器仍由宿主提供。新增平台时主要工作是 ABI shim 和 host ops，
不要把 VFS/socket/调度器状态塞进库内。

### 运行测试

依赖：C 编译器、`make`、Python 3、`kproc` 头文件（默认 `../kproc/include`）。

```sh
make lib                    # 只构建 build/libks.a
make lib-aarch64            # 用 AArch64 fake host 编译模块化库（仅编译）
make test                   # x86_64 fake host smoke（388 项检查）
make audit                  # include/模块依赖审计
make single-header          # 生成 build/single-header/ks.h
make check-single-header    # x86_64 编译/链接/运行单头 + AArch64 编译检查
make test-all               # check-single-header + test + audit
```

单头生成和检查脚本：

- [tools/amalgamate.py](tools/amalgamate.py)
- [tools/stb_prelude.h](tools/stb_prelude.h)
- [tests/check_single_header.py](tests/check_single_header.py)

`check-single-header` 默认用 PATH 中的 `aarch64-linux-gnu-gcc` 做 AArch64
编译检查（可用 `AARCH64_CC` 覆盖），包括默认 prelude 和宿主提供
`trap_frame_t`/`NUM_REGS` 的 `KS_HOST_SHIM` 两种模式；只编译不运行 AArch64
二进制。

更多文档：

- [docs/kt-demo-history.md](docs/kt-demo-history.md)：kt-demo 集成时期的历史说明
- [docs/roadmap.md](docs/roadmap.md)：历史阶段路线
- [docs/avatar-next-commit.txt](docs/avatar-next-commit.txt)：设计来源的 avatar commit

许可证：MIT，见 [LICENSE](LICENSE)。版本号见 [VERSION](VERSION)。
