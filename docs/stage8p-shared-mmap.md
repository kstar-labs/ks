# Stage 8P：MAP_SHARED file-backed mmap 写回

Stage 8P 在 Stage 8O 的 eager file-backed mmap 上增加 ramfs MAP_SHARED
写回：mmap 时从文件填充页，写映射页，munmap/进程清理时把页内容写回 node。

## host 文件接口

[`host/host_fs.h`](../host/include/host_fs.h) / [`host/host_fs.c`](../host/host_fs.c)：

- `host_fs_mmap_node(fd, node_index, size, writable)`：
  - 只接受 ramfs NODE 文件，ext4 返回 ENOSYS；
  - 返回 node index、文件大小、fd 是否可写（非 read_only 且非 O_RDONLY）；
- `host_fs_mmap_writeback(node_index, offset, buf, len)`：
  - 直接写全局 ramfs node data；
  - 只写回原文 EOF 以内的部分，超出部分截断；
  - read_only node 返回 EACCES。

## 映射跟踪

[`host/user_mode.c`](../host/user_mode.c) 的 `user_map_entry` 增加：

```c
bool shared;
int file_node;
uint64_t file_offset;
```

- MAP_SHARED ramfs 映射逐页设置 `file_node/file_offset/shared`；
- `user_map_writeback()` 在 `user_process_unmap_try()`、
  `user_process_unmap_all()` 和 fork 失败清理中写回；
- fork 子进程复制页时复制 shared/file_node/file_offset 属性；
- MAP_SHARED 的 PROT_WRITE 要求 fd 可写，否则 EACCES；
- MAP_SHARED ext4 返回 ENOSYS；
- MAP_SHARED 未实现真正共享页（fork 后仍是独立副本，只是两边各自写回文件）。

## TLB 修复

用户 mmap 路径此前在 `user_process_map_try()`/unmap 路径没有失效 TLB；同一
VA 先以 PROT_READ 映射、munmap、再以 MAP_SHARED PROT_READ|PROT_WRITE 映射
时，残留的只读 TLB 项会导致写 #PF。Stage 8P 在 map/unmap 后调用
`arch_tlb_invlpg(va)`（与 mprotect 路径一致），修复该问题。

## 用户测试

```text
openat("/tmp/mmap_shared", O_CREAT|O_RDWR|O_TRUNC)
write("shared-init")
mmap(4096, PROT_READ|PROT_WRITE, MAP_SHARED, fd, 0)
写映射内容 = "shared-new"
munmap -> writeback 到 ramfs node
open O_RDONLY -> read(10) == "shared-new"
```

关键输出：

```text
kt-demo: MAP_SHARED writeback PASS
```

SMP=1/4/8 通过；独立 fake host smoke 仍为 179 项，审计仍为 0 missing/0
disabled-module dependencies。

## 边界与后续

- MAP_SHARED 只支持 ramfs，不支持 ext4/真实文件回写；
- 没有 msync/异步写回；只有 unmap 或进程清理时写回；
- 没有真正共享页、页缓存、文件截断失效或 COW；
- fork 后的 MAP_SHARED 仍是页副本，不是共享匿名/文件页；
- Stage 8Q 已补 RLIMIT_AS/DATA；下一步：线程组 exit_group/自动回收、ext4
  shared writeback、Stage 9I 真实网络评估。
