# Stage 8A：宿主 brk / mmap / munmap

Stage 8 的第一块是 host memory ops 中的用户地址空间操作。库侧已经通过
`struct syscall_host_memory_ops` 转发 `brk/sbrk/mmap/munmap/mprotect/mremap`；
本阶段由 kt-demo 注册 `brk`、`mmap`、`munmap`，为后续进程/exec 和更完整的 mm
边界提供可用的匿名内存。

## kt-demo 实现

[`host/user_mode.c`](../host/user_mode.c)：

- 每个 `user_mode_process` 增加 `heap_base/heap_end`；ELF 加载器在建立
  PT_LOAD 映射后取最高页末尾作为 heap base，并拒绝越过 mmap 区；
- 用户 VA 布局：
  - ELF 段从 `USER_BASE` 开始；
  - heap 从 ELF 末尾增长，上限为 `USER_MMAP_BASE = USER_BASE + 8 MiB`；
  - 匿名 mmap 区从 `USER_MMAP_BASE` 到 `USER_STACK_VA`；
  - 栈固定在 `USER_STACK_VA`；
- 新增 `user_data_try_alloc()`、`user_process_map_try()`、
  `user_process_unmap_try()` 和 `user_range_free()`，失败可回滚，不 panic；
- `brk`：
  - `addr == 0` 返回当前堆末端；
  - 扩展按页分配/映射；缩小按页解除映射并释放数据页；
  - 失败返回旧的堆末端；
- `mmap`：
  - 支持 `MAP_PRIVATE|MAP_ANONYMOUS`、`MAP_SHARED|MAP_ANONYMOUS`、
    `MAP_FIXED`；文件映射以及未知 flag 返回 `-ENOSYS/-EINVAL`；
  - 页属性按 PROT_READ/WRITE 设置；由于当前尚未启用 NX，execute 始终为真；
  - 非固定地址在 mmap 区按页 first-fit；
- `munmap`：解除 mmap 区内已映射页，释放 owned page；
- 仍然保留当前的用户数据页池（64 页）、页表页池（16 页）和 map 表（64 项）
  上限。

## 用户验证

[`user/demo_user.c`](../user/demo_user.c)：

```text
brk(0) -> brk(brk0 + 4096) -> 写堆页 -> brk(brk0) -> brk(0)==brk0
mmap(anon 4096) -> 写页 -> munmap
```

关键输出：

```text
kt-demo: brk/mmap/munmap PASS
```

SMP=1/4/8 均通过；Stage 8A 时点库独立 fake host smoke 为 166 项
（Stage 8B 后当前为 179）。

## 边界与后续

- 仅匿名映射；文件映射、COW、共享页和 mmap 文件内容尚未实现；
- Stage 8A 时点 `mprotect`、`mremap`、`sbrk` 的 host 回调为空，返回
  `-ENOSYS`（后续 Stage 8C 已补齐）；
- 未启用 NX，所有用户页仍可执行；PROT_EXEC 目前不产生差异；
- 用户页和 map 表容量仍是固定池；还没有用户 #PF 缺页分配/fixup；
- Stage 8B 已补入 host nanosleep，Stage 8C 已补入 mprotect/mremap，Stage 8D
  已补入 host fork/wait，Stage 8E 已补入 host execve，Stage 8F 已补入 host
  signal，Stage 8G 已补入 CLONE_VM 线程；下一步继续 Stage 8：futex、
  rlimit/times/umask/prctl。
