# Stage 8I：host rlimit / umask / prctl / times

Stage 8I 把进程资源与属性策略接入 host task port：rlimit（get/set/prlimit64）、
umask、prctl 子集和 times。状态按用户进程保存，线程共享，fork 复制，exec
保留（当前简化语义）。

## host task port

[`syscall_host.h`](../vendor/avatar-next/include/syscall_host.h) 新增：

```c
#define SYSCALL_LAB_RLIMIT_COUNT 16U
#define SYSCALL_LAB_TASK_NAME_LEN 16U

struct syscall_host_rlimit { uint64_t cur; uint64_t max; };

struct syscall_host_task_policy {
    struct syscall_host_rlimit rlimits[SYSCALL_LAB_RLIMIT_COUNT];
    uint32_t umask;
    uint8_t dumpable;
    uint8_t no_new_privs;
    uint32_t pdeathsig;
    char name[SYSCALL_LAB_TASK_NAME_LEN];
    uint64_t start_time_ns;
};
```

task ops 增加 `task_policy()`，包装为 `syscall_lab_task_policy()`。

## 库侧

[`syscall_host_core.c`](../vendor/avatar-next/kernel/linux/syscall_host_core.c)：

- `getrlimit`/`setrlimit`/`prlimit64`：
  - 校验资源 0..15、用户指针和 cur<=max；
  - 非 root 不能提高硬限制；RLIMIT_NOFILE 硬上限 1024*1024，超过返回 EPERM；
  - `prlimit64` 的 old_limit 返回修改前的值；只支持 pid=0/当前进程，其他 pid
    返回 ESRCH；
  - 资源消费尚未由宿主强制执行；
- `umask`：读旧值、写 `(mask & 0777)`；
- `prctl`：
  - PR_SET/GET_PDEATHSIG、
  - PR_GET/SET_DUMPABLE（0/1）、
  - PR_SET/GET_NAME（15/16 字节任务名）、
  - PR_SET/GET_NO_NEW_PRIVS；
  - 其他 option 返回 EINVAL；
- `times`：
  - 返回启动后 100 Hz tick 数；
  - 写 `struct tms` 四个 64-bit tick 字段；当前 host CPU time 端口未提供真实
    utime/stime，使用进程创建以来的 wall 时间减去 stime 作为 utime，stime=0；
- 用户指针均经 copy_*_user_bytes。

## kt-demo 宿主

[`host/user_mode.c`](../host/user_mode.c)：

- 每个 `user_mode_process` 增加 task policy；
- 默认值：RLIMIT_NOFILE cur=1024/max=1 MiB，RLIMIT_STACK cur=8 MiB，
  RLIMIT_CORE=0，RLIMIT_NICE/RTPRIO=0，其余 infinity；umask=0022、
  dumpable=1、name="user"、start_time_ns 在进程初始化时记录；
- fork 复制父策略但重置 start_time_ns；exec 保留；CLONE_VM 线程共享同一
  process 的 policy；
- 当前 umask 只保存返回值，尚未应用到 ramfs/ext4 新文件 mode；rlimit 也尚未
  约束 fd/addr space 等实际资源。

## 用户测试

```text
getrlimit(NOFILE) -> cur=1024 max=1MiB
setrlimit(NOFILE, cur=2048, max=1MiB) -> getrlimit cur=2048
prlimit64(0, NOFILE, new=4096, old) -> old.cur=2048
umask(0077) == 0022；umask(0022) == 0077；恢复旧值
prctl(PR_SET_NAME,"kt-user") -> PR_GET_NAME=="kt-user"
PR_GET_DUMPABLE==1；SET 0 -> GET 0；恢复 1
PR_SET_NO_NEW_PRIVS=1 -> PR_GET_NO_NEW_PRIVS==1
times(&tms) > 0，tms_utime <= elapsed ticks
```

关键输出：

```text
kt-demo: rlimit/umask/prctl/times PASS
```

SMP=1/4/8 通过；独立 fake host smoke 仍为 179 项，审计仍为 0 missing/0
disabled-module dependencies。

## 边界与后续

- rlimit 只是可查询/修改的状态，尚未强制执行（NOFILE、STACK、DATA、AS 等）；
- umask 尚未应用到文件创建；prlimit64 只能操作当前进程；
- `times` 的 utime 是 wall 时间模拟，stime=0；没有真实 CPU 时间端口；
- 没有 getgroups/setgroups、robust list、personality；
- Stage 9A/9B/9C/9D/9E 已补网络链路；Stage 8J 已补阻塞 EINTR；Stage 8K 已强制
  NOFILE 并应用 umask；Stage 8L 已补 SA_RESTART；下一步继续 Stage 8 的线程组/
  futex 扩展和其他 rlimit。
