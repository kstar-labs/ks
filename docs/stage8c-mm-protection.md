# Stage 8C：host mprotect / mremap / sbrk

Stage 8A 已提供匿名 `brk`/`mmap`/`munmap`；Stage 8C 把
`struct syscall_host_memory_ops` 剩余的回调补齐到可使用状态，并补上
`mprotect`/`mremap` 用户测试。

## 实现

[`host/user_mode.c`](../host/user_mode.c)：

- `mprotect`：
  - 校验页对齐、长度和 PROT 位；
  - 逐页检查用户映射存在，用 `km_pgtable_update_page()` 修改现有叶项的
    R/W/属性，不重新分配用户页；
  - 用户根当前处于激活状态，因此显式在 break-before-make 前后执行
    `arch_tlb_invlpg()`；
  - 当前仍未启用 NX，execute 始终为真，PROT_EXEC 暂不产生差异；
- `mremap`：
  - 支持匿名映射的原地缩小、无 `MREMAP_MAYMOVE` 时的原地扩展（仅当紧邻页
    空闲）、`MREMAP_MAYMOVE` 复制搬移和 `MREMAP_FIXED`；
  - 搬移时按旧页属性复制内容，扩展出的新页清零；完成后解除旧映射并释放旧页；
  - 拒绝 `MREMAP_DONTUNMAP`、未知 flag、与旧范围重叠的固定目标，以及未映射的
    旧范围；
  - 仍无 VMA/COW/文件映射，搬移采用整页复制；
- `sbrk`：
  - 以 host `brk` 为底座包装；返回旧 break 或失败 `-1`；
  - 当前 `SYSCALL_LAB_ENABLE_AVATAR_ABI=0`，Linux 用户路径使用 `brk(2)`，
    `sbrk` 仅供 host memory port 完整性。

## 验证

用户测试：

```text
mmap(anon 4096) -> 写 pattern
mprotect(PROT_READ) -> 用户读回
clock_gettime 写入该页 -> copy_to_user 返回 -EFAULT（证明 PTE 写位已清除）
mprotect(RW) -> clock_gettime 写入成功
mremap(4096 -> 8192, MAYMOVE) -> 读旧页、写新页
mremap(8192 -> 4096, MAYMOVE) -> 原地址保留首字节
munmap
mprotect(非页对齐) -> -EINVAL
```

关键输出：

```text
kt-demo: mprotect/mremap PASS
```

SMP=1/4/8 通过；库独立 fake host smoke 仍为 179 项，审计不变。

## 边界与后续

- 用户页仍全部可执行（NX 未启用）；读/写保护已写入页表，用户测试通过内核
  `copy_to_user` 验证只读页返回 `-EFAULT`，但没有尝试触发用户 #PF（也还没有
  用户 #PF fixup）；
- 没有 VMA 对象、COW、文件映射和 `MREMAP_DONTUNMAP`；
- `mremap` 扩展/搬移为整页复制，不保留页内容共享；
- Stage 8D 已补入 host fork/wait，Stage 8E 已补入 host execve，Stage 8F 已补入
  host signal，Stage 8G 已补入 CLONE_VM 线程；下一步继续 Stage 8：futex、
  rlimit/times/umask/prctl。
