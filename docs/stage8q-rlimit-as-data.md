# Stage 8Q：RLIMIT_AS / RLIMIT_DATA 强制执行

Stage 8Q 在 host mmap/brk 路径强制执行 RLIMIT_AS 与 RLIMIT_DATA，不再让 rlimit
只是可读写的策略字段。

## host 检查

[`host/user_mode.c`](../host/user_mode.c)：

- `user_host_mmap()`：
  - 在参数/权限校验后、分配页前检查 `rlimits[9].cur`（RLIMIT_AS）；
  - current = map_count * 4 KiB；
  - 如果 len 或 current+len 超过 limit，返回 `-ENOMEM`；
- `user_host_brk()` 在增长分支检查：
  - `rlimits[2].cur`（RLIMIT_DATA）：新 heap 大小 = req - heap_base；
  - `rlimits[9].cur`（RLIMIT_AS）：新增页 + 现有 map_count 页；
  - 超限时返回旧 brk，不分配任何页；
- 两个 limit 为 UINT64_MAX 时保持原行为。

## 用户测试

```text
getrlimit(RLIMIT_AS) -> as_old
setrlimit(RLIMIT_AS, cur=0, max=as_old.max)
mmap(4096, PROT_READ|WRITE, MAP_PRIVATE|ANON) == -ENOMEM (-12)
setrlimit(RLIMIT_AS, as_old)

getrlimit(RLIMIT_DATA) -> data_old
setrlimit(RLIMIT_DATA, cur=0, max=data_old.max)
brk0 = brk(0); brk(brk0+4096) == brk0   # 失败返回旧 brk
setrlimit(RLIMIT_DATA, data_old)
```

关键输出：

```text
kt-demo: RLIMIT_AS/DATA enforcement PASS
```

SMP=1/4/8 通过；独立 fake host smoke 仍为 179 项，审计仍为 0 missing/0
disabled-module dependencies。

## 边界与后续

- 只强制 RLIMIT_AS 和 RLIMIT_DATA；RLIMIT_STACK/CPU/NPROC/NICE/RTPRIO 等仍
  只是策略字段；
- RLIMIT_AS 以当前 map 页数估算，不含未映射的 VMA/页表开销；
- brk 失败返回旧 break；没有 RLIMIT_DATA 对 mmap 的影响；
- 设置/恢复 rlimit 仍由 host prlimit64 处理，没有完整权限检查；
- 下一步：线程组 exit_group/自动回收、其他 rlimit、Stage 9I 真实网络评估。
