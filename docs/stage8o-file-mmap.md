# Stage 8O：file-backed mmap（eager private）

Stage 8O 支持 MAP_PRIVATE 的 file-backed mmap：宿主按文件内容填充映射页，
文件与映射页解耦，写入不会回写文件。

## host file helpers

[`host/host_fs.h`](../host/include/host_fs.h) / [`host/host_fs.c`](../host/host_fs.c)：

- `host_fs_pread(fd, offset, buf, len)`：
  - ramfs NODE：按 offset 从 node data 复制，检查只读/写权限；
  - ext4：保存 handle 当前偏移，lseek 到 offset 读取，再恢复原偏移；
  - 其他 fd kind 返回 EINVAL；
- `host_fs_file_size(fd)`：ramfs node size 或 ext4 fstat size；
- `HOST_FS_FILE_MAX` 从 32 KiB 提升到 48 KiB：用户 ELF 加入本轮测试后
  达到 32840 字节，超过旧上限会导致 `/demo` node 的 embedded ELF 不复制且
  `read_only` 未设置，exec 测试会意外以 O_RDWR 打开 `/demo`。

## mmap 路径

[`host/user_mode.c`](../host/user_mode.c) 的 `user_host_mmap()`：

- `MAP_ANONYMOUS` 仍走原路径；
- file-backed：
  - 要求 fd 有效、offset 页对齐、MAP_PRIVATE；
  - MAP_SHARED file-backed 返回 ENOSYS（当前 eager 复制没有回写语义）；
  - 通过 `host_fs_file_size()` 取得文件大小；
  - 每页先分配并清零，再对落在 EOF 内的部分调用 `host_fs_pread()` 填充；
  - EOF 之后的页保持零；
  - 文件读取失败会回收已映射页；
- `munmap/mprotect/mremap` 对这些普通用户页继续生效。

## 用户测试

```text
openat("/tmp/mmap_probe", O_CREAT|O_RDWR|O_TRUNC)
write("file-mmap-data")
openat(..., O_RDONLY)
mmap(len=4096, PROT_READ, MAP_PRIVATE, fd, 0)
比较映射内容 == "file-mmap-data"
munmap / close
```

关键输出：

```text
kt-demo: file-backed mmap PASS
```

SMP=1/4/8 通过；独立 fake host smoke 仍为 179 项，审计仍为 0 missing/0
disabled-module dependencies。

## 边界与后续

- 只支持 MAP_PRIVATE；MAP_SHARED 的写回/共享页未实现；
- 映射在 mmap 时 eager 读取，不是 page fault 时按需读入；
- 没有页缓存、文件截断失效、COW、文件写入回写；
- 文件 offset 通过 lseek 保存/恢复，没有独立 pread 后端；
- Stage 8P 已补 ramfs MAP_SHARED 写回；下一步：线程组 exit_group/自动回收、
  ext4 shared writeback/COW 或 Stage 9I 真实网络评估。
