# ks — modular source layout

This directory is the source tree for the host-only ks syscall ABI library.

- `include/`：公开头文件，包括 `ks.h`、`ks_host.h`、ABI shim 和 Linux ABI 类型；
- `src/`：syscall 分发、host ports、配置和 `pmap_compat.c`；
- `net/`：native socket 代码，仅作为后续 host net 实现的参考保留，不参与构建；
- `COMMIT.txt`、`LICENSE`：来源与许可证记录。

宿主编译模块化源码时，需要同时把 `include/` 和 `src/` 加入 include 路径：

```text
vendor/avatar-next/include
vendor/avatar-next/src
```

公开入口仍然是 `include/ks.h`；库只暴露 `ks_handler(trap_frame_t *)`，
具体进程、文件、内存和网络对象通过 `ks_host_*_ops` 由宿主提供。
