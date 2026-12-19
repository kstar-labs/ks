/*
   ks_host.h - syscall 库的宿主接口

   库本身不直接访问物理页、页表、用户地址空间布局或具体 task_t。宿主需要提供：
     - user memory copy / range check
     - 内存信息（sysconf/sysinfo 使用）
     - 用户信号返回蹦床页
     - brk/sbrk/mmap/munmap/mprotect/mremap
     - 时间、CPU、平台/RT 控制
     - 当前 task 的身份、TLS base、CPU 时间、exit/yield

   所有操作都通过宿主注册。未注册对应函数时，库返回失败（EFAULT/ENOSYS/0）。
   Stage 3 加入内存接口，Stage 4A 加入时间/CPU/平台/RT 系统接口，Stage 4B
   加入最小的 task/current/identity/exit/yield/TLS 接口，Stage 4C 加入日志/控制台
   接口，Stage 7 加入文件/fd 接口。完整的 signal/futex 语义仍留在原始
   avatar-next core 中，作为后续 host port。
*/
#ifndef KS_HOST_H
#define KS_HOST_H

#include "ktypes.h"
#include "ks_arg.h"
#include "ks_signal.h"

struct ks_host_memory_ops {
    /* 用户内存访问：成功返回 0，失败返回负值。 */
    int (*copy_from_user)(void *kdst, const void *usrc, uint64_t len);
    int (*copy_to_user)(void *udst, const void *ksrc, uint64_t len);
    int (*copy_string_from_user)(const char *usrc, char *kdst, int maxlen);
    int (*copy_string_to_user)(const char *ksrc, char *udst, int maxlen);
    bool (*user_range_accessible)(const void *uptr, uint64_t len);

    /* 内存信息。返回 0 表示宿主没有提供信息。 */
    uint64_t (*total_pages)(void);
    uint64_t (*free_pages)(void);
    uint64_t (*page_size)(void);

    /* 用户信号返回蹦床地址；0 表示没有固定蹦床。 */
    uint64_t (*sigret_page)(void);

    /*
       进程地址空间操作。语义与库原本的 sys_brk/sys_sbrk/sys_mmap 等一致；
       函数指针不存在时，库返回 -ENOSYS（brk/sbrk 以负值指针形式返回）。
    */
    void *(*brk)(void *addr);
    void *(*sbrk)(int64_t increment);
    uint64_t (*mmap)(uint64_t addr, uint64_t len, int prot, int flags, int fd, uint64_t offset);
    uint64_t (*munmap)(uint64_t addr, uint64_t len);
    uint64_t (*mprotect)(uint64_t addr, uint64_t len, int prot);
    uint64_t (*mremap)(uint64_t old_addr, uint64_t old_size, uint64_t new_size, int flags, uint64_t new_addr);

    /* 库内部临时缓冲（execve 的 argv/envp 复制等）。未注册时相关操作返回
       -ENOMEM；分配失败返回 NULL。 */
    void *(*alloc)(uint64_t size);
    void (*free)(void *ptr);
};

struct ks_host_system_ops {
    /* 单调时间（纳秒）与启动后毫秒数。 */
    uint64_t (*monotonic_ns)(void);
    uint64_t (*uptime_ms)(void);

    /* 忙等待；真实的睡眠/调度由后续 task/sched port 提供。 */
    void (*delay_ms)(uint32_t ms);

    /* 当前 CPU、在线 CPU 数量。 */
    uint32_t (*current_cpu)(void);
    uint32_t (*cpu_count)(void);

    /* syscall 延迟统计回调；可为空。 */
    void (*syscall_latency)(uint64_t duration_ns, uint32_t syscall_nr);

    /* 平台重启/关机。执行成功通常不会返回；不可用时返回负 errno。 */
    int (*reboot)(void);
    int (*shutdown)(void);
};

/*
   Logging/console host port. The library does not own a UART or a formatter:
   - vprintf receives the original format string and va_list;
   - vformat is optional C99 va_list -> buffer formatting (used by the syscall
     trace renderer);
   - write is raw console/log output (used by the legacy SYS_WRITE ABI).
   Unregistered operations are no-ops except write, which returns -ENOSYS.
*/
struct ks_host_log_ops {
    void (*vprintf)(uint32_t level, uint64_t module, const char *fmt, ks_va_list ap);
    int (*vformat)(char *buf, int size, const char *fmt, ks_va_list ap);
    int (*write)(const char *buf, uint64_t len);
};

/* Signal state host port (Stage 8F). The host owns the storage; the library
   implements Linux signal semantics on top of these fields. */
#define KS_SA_RESTART 0x10000000ULL

struct ks_host_sigaction {
    uint64_t handler;
    uint64_t flags;
    uint64_t restorer;
    uint64_t mask;
};

struct ks_host_signal_state {
    struct ks_host_sigaction actions[KS_NSIG];
    uint64_t pending;
    uint64_t pending_tid[KS_NSIG];
    uint64_t blocked;
    uint64_t saved_blocked;
    uint64_t altstack_sp;
    uint64_t altstack_size;
    uint64_t frame_sp;
    /* Library-maintained syscall restart info for SA_RESTART. */
    uint64_t restart_syscall_nr;
    uint64_t restart_rip;
};

#define KS_RLIMIT_COUNT  16U
#define KS_TASK_NAME_LEN 16U
#define KS_TASK_GROUPS_MAX 32U

struct ks_host_rlimit {
    uint64_t cur;
    uint64_t max;
};

struct ks_host_task_policy {
    struct ks_host_rlimit rlimits[KS_RLIMIT_COUNT];
    uint32_t umask;
    uint8_t dumpable;
    uint8_t no_new_privs;
    uint32_t pdeathsig;
    char name[KS_TASK_NAME_LEN];
    uint64_t start_time_ns;
    uint64_t robust_list;
    uint32_t personality;
};

struct ks_host_task_ops {
    /* 当前任务身份。current_pid 是进程 ID（Linux getpid），current_tid 是线程 ID
       （Linux gettid；原私有 ABI 和历史 tracing 使用该值）。 */
    uint32_t (*current_pid)(void);
    uint32_t (*current_tid)(void);
    uint32_t (*current_ppid)(void);
    uint32_t (*current_uid)(void);
    uint32_t (*current_euid)(void);
    uint32_t (*current_gid)(void);
    uint32_t (*current_egid)(void);

    /* 修改当前进程的 UID/GID 凭据。未修改的字段填当前值即可。 */
    int (*set_current_ids)(uint32_t uid, uint32_t euid,
                           uint32_t gid, uint32_t egid);

    /* 进程组/会话。pid==0 表示当前任务；get* 写入 *out 并返回 0 或负 errno。
       setpgid(pid, 0) 和 setsid 的具体语义由宿主实现。 */
    int (*setpgid)(int pid, int pgid);
    int (*getpgid)(int pid, uint32_t *pgid);
    int (*getsid)(int pid, uint32_t *sid);
    int (*setsid)(uint32_t *sid);

    /* 补充组。getgroups 最多填 capacity 个组并写 *count；成功后返回 0。
       setgroups 的权限检查（euid==0）由库保留，宿主只保存状态。 */
    int (*getgroups)(uint32_t *groups, uint32_t capacity, uint32_t *count);
    int (*setgroups)(const uint32_t *groups, uint32_t count);

    /* 当前任务所在的 Linux 用户态上下文；供 tracing 门控使用。 */
    bool (*current_is_user_process)(void);

    /* 当前活跃进程数；sysinfo.procs 使用。 */
    uint32_t (*process_count)(void);

    /* x86_64 TLS: arch_prctl(ARCH_SET_FS/ARCH_GET_FS)。 */
    uint64_t (*current_fs_base)(void);
    int (*set_current_fs_base)(uint64_t fs_base);

    /* 当前任务的 CPU 时间（纳秒）；getrusage(RUSAGE_SELF/THREAD)。 */
    void (*current_cpu_times)(uint64_t *utime_ns, uint64_t *stime_ns);

    /* 退出当前任务。宿主必须实现且不能返回；返回会让库无法返回用户态。 */
    void (*exit_current)(int status);

    /* 被默认信号动作终止时退出当前任务。未实现时库退回
       exit_current(128 + sig)，但父进程 wait 无法看到 exit_signal。 */
    void (*exit_current_signal)(int sig);

    /* 让出当前 CPU。成功返回 0，不支持返回负 errno。 */
    int (*yield_current)(void);

    /* 睡到 monotonic deadline_ns；到期返回 0。可被信号打断时返回 -EINTR，
       库会计算剩余时间并回填 nanosleep 的 rem 参数。 */
    int (*sleep_until_ns)(uint64_t deadline_ns);

    /* 复制当前进程或创建共享地址空间线程；返回子 PID/TID 或负 errno。
       child_stack 是 CLONE_VM 线程的新栈（fork 时为 0）；parent_tidptr、
       tls、child_tidptr 对应 clone(2) 的参数；frame 是当前 syscall 的
       trap frame 指针。宿主负责按 flags 实现 fork/thread 语义。 */
    int (*clone_current)(uint64_t flags, uint64_t child_stack,
                         uint64_t parent_tidptr, uint64_t tls,
                         uint64_t child_tidptr, void *frame);

    /* 等待并回收一个子进程。返回子 PID；WNOHANG 无结果返回 0；失败负 errno。
       exit_code 是原始退出码；exit_signal 非 0 表示子进程被该信号终止；
       utime/stime 为子进程 CPU 时间（纳秒，可为 NULL）。 */
    int (*wait_child)(int pid, int options, int *exit_code,
                      int *exit_signal, uint64_t *utime_ns,
                      uint64_t *stime_ns);

    /* Linux set_tid_address(2)：记录当前任务的 clear_child_tid 并在任务退出
       时清零、唤醒等待者；返回当前 TID。 */
    uint32_t (*set_tid_address)(uint64_t uaddr);

    /* exit_group(2)：终止当前线程组并回收；与 exit_current 不同，它必须让
       线程组内所有任务退出。宿主不实现时库退回 exit_current。 */
    void (*exit_group_current)(int status);

    /* 用宿主文件系统加载并替换当前进程映像；成功时改写 trap frame 并以 0
       返回，失败返回负 errno 且保持当前进程不变。argv/envp 是内核地址。
       dirfd/path/flags 同时服务 execve（dirfd=AT_FDCWD, flags=0）和
       execveat；宿主负责按 dirfd 与 AT_EMPTY_PATH 规则解析 path。 */
    int (*exec_current)(int dirfd, const char *path, uint64_t flags,
                        char *const argv[], char *const envp[],
                        void *frame);

    /* 当前用户进程的信号状态；非用户任务返回 NULL。 */
    struct ks_host_signal_state *(*signal_state)(void);

    /* 向 pid/tid 投递信号。tid==0 时 pid 采用 kill 语义；否则按线程查找，
       pid>0 还要校验线程组 ID。sig==0 仅做存在性检查。 */
    int (*send_signal)(int pid, int tid, int sig);

    /* futex 基本操作。wait 检查 uaddr 当前值后阻塞，deadline_ns 为绝对
       monotonic 截止时刻（UINT64_MAX 表示无超时）；wake 最多唤醒 count 个
       等待者。返回 0/-EAGAIN/-ETIMEDOUT/-EFAULT 或唤醒数量。 */
    int (*futex_wait)(uint64_t uaddr, uint32_t expected, uint64_t deadline_ns);
    int (*futex_wake)(uint64_t uaddr, int count);

    /* 当前用户进程的 rlimit/umask/prctl 状态；非用户任务返回 NULL。 */
    struct ks_host_task_policy *(*task_policy)(void);

    /* 按 PID 查找任务 policy（用于 prlimit64 的跨进程查询）。找到时返回
       policy 并填写该任务当前 uid/euid；找不到返回 NULL。 */
    struct ks_host_task_policy *(*task_policy_by_pid)(int pid,
                                                       uint32_t *uid,
                                                       uint32_t *euid);

    /* Per-task signal mask (blocked set) and saved mask used across a user
       signal handler.  Signal actions/pending remain process-shared. */
    uint64_t (*signal_mask_get)(void);
    void (*signal_mask_set)(uint64_t mask);
    uint64_t (*signal_saved_mask_get)(void);
    void (*signal_saved_mask_set)(uint64_t mask);
};

/* 在启动阶段、任何 syscall 之前注册；ops 指向宿主静态存储。 */
void ks_set_memory_ops(const struct ks_host_memory_ops *ops);
void ks_set_system_ops(const struct ks_host_system_ops *ops);
void ks_set_task_ops(const struct ks_host_task_ops *ops);
void ks_set_log_ops(const struct ks_host_log_ops *ops);

/*
   File/fd host port (Stage 7).

   库负责 syscall ABI、用户指针检查和 errno 转换；宿主负责当前进程的 fd 表、
   路径解析和文件对象。ops 中的 path/buffer 都是内核地址，且隐式作用于当前
   进程（与 task ops 相同）。未注册的 op 返回 -ENOSYS。

   这里的 open flags 是规范的 asm-generic/x86_64 位布局；库会在进入 host
   op 前把目标架构的原始 flags 归一化，宿主不必知道用户架构。目录项类型、
   S_IF* 和 seek/access 常量也列在下面，避免宿主重复定义魔数。
*/

/* canonical open(2) flags (asm-generic/x86_64 layout) */
#define KS_O_RDONLY    00000000
#define KS_O_WRONLY    00000001
#define KS_O_RDWR      00000002
#define KS_O_ACCMODE   00000003
#define KS_O_CREAT     00000100
#define KS_O_EXCL      00000200
#define KS_O_NOCTTY    00000400
#define KS_O_TRUNC     00001000
#define KS_O_APPEND    00002000
#define KS_O_NONBLOCK  00004000
#define KS_O_DSYNC     00010000
#define KS_O_ASYNC     00020000
#define KS_O_DIRECT    00040000
#define KS_O_LARGEFILE 00100000
#define KS_O_DIRECTORY 00200000
#define KS_O_NOFOLLOW  00400000
#define KS_O_NOATIME   01000000
#define KS_O_CLOEXEC   02000000
#define KS_O_SYNC      04010000

/* canonical *at flags and dirfd sentinel */
#define KS_AT_FDCWD            (-100)
#define KS_AT_SYMLINK_NOFOLLOW 0x100
#define KS_AT_REMOVEDIR        0x200
#define KS_AT_EMPTY_PATH       0x1000

/* seek whence */
#define KS_SEEK_SET 0
#define KS_SEEK_CUR 1
#define KS_SEEK_END 2

/* access(2) mode bits */
#define KS_F_OK 0
#define KS_X_OK 1
#define KS_W_OK 2
#define KS_R_OK 4

/* renameat2 flags */
#define KS_RENAME_NOREPLACE 1
#define KS_RENAME_EXCHANGE  2
#define KS_RENAME_WHITEOUT  4

/* file type bits used by struct ks_host_stat.mode */
#define KS_S_IFMT   0170000
#define KS_S_IFREG  0100000
#define KS_S_IFDIR  0040000
#define KS_S_IFCHR  0020000
#define KS_S_IFIFO  0010000
#define KS_S_IFSOCK 0140000
#define KS_S_IFLNK  0120000

/* Linux dirent64 d_type values */
#define KS_DT_UNKNOWN 0
#define KS_DT_FIFO    1
#define KS_DT_CHR     2
#define KS_DT_DIR     4
#define KS_DT_BLK     6
#define KS_DT_REG     8
#define KS_DT_LNK     10
#define KS_DT_SOCK    12
#define KS_DT_WHT     14

/* fcntl(2) commands and fd flags used by the host fd table.
   More locking commands can be added later; unknown commands return -EINVAL. */
#define KS_F_DUPFD         0
#define KS_F_GETFD         1
#define KS_F_SETFD         2
#define KS_F_GETFL         3
#define KS_F_SETFL         4
#define KS_F_DUPFD_CLOEXEC 1030
#define KS_FD_CLOEXEC      1

/* Minimal TTY ioctl requests and host-neutral layouts. */
#define KS_TCGETS     0x5401
#define KS_TCSETS     0x5402
#define KS_TCSETSW    0x5403
#define KS_TCSETSF    0x5404
#define KS_TIOCGWINSZ 0x5413
#define KS_TIOCSWINSZ 0x5414

struct ks_host_termios {
    uint32_t c_iflag;
    uint32_t c_oflag;
    uint32_t c_cflag;
    uint32_t c_lflag;
    uint8_t c_line;
    uint8_t c_cc[19];
};

struct ks_host_winsize {
    uint16_t ws_row;
    uint16_t ws_col;
    uint16_t ws_xpixel;
    uint16_t ws_ypixel;
};

/* epoll(7) constants (Linux uapi values). */
#define KS_EPOLLIN       0x001
#define KS_EPOLLOUT      0x004
#define KS_EPOLLERR      0x008
#define KS_EPOLLHUP      0x010
#define KS_EPOLLRDHUP    0x2000
#define KS_EPOLLET       (1U << 31)
#define KS_EPOLL_CTL_ADD 1
#define KS_EPOLL_CTL_DEL 2
#define KS_EPOLL_CTL_MOD 3
#define KS_EPOLL_CLOEXEC 0x80000

struct ks_host_epoll_event {
    uint32_t events;
    uint64_t data;
};

/* eventfd2(2) flags (Linux uapi values). */
#define KS_EFD_SEMAPHORE 0x00001
#define KS_EFD_NONBLOCK  0x00800
#define KS_EFD_CLOEXEC   0x80000

/* Linux getdents64 record prefix. d_name starts at byte 19 and records are
   padded to an 8-byte boundary. Hosts fill this raw Linux ABI layout; the
   library copies the host result to the user. */
#define KS_DIRENT64_HEADER_SIZE      19U
#define KS_DIRENT64_RECLEN(name_len) ((KS_DIRENT64_HEADER_SIZE + (name_len) + 1U + 7U) & ~7U)

struct ks_host_dirent64 {
    uint64_t d_ino;
    int64_t d_off;
    uint16_t d_reclen;
    uint8_t d_type;
    char d_name[];
};

/* Linux poll(2) event bits (same across supported 64-bit ABIs). */
#define KS_POLLIN   0x0001
#define KS_POLLPRI  0x0002
#define KS_POLLOUT  0x0004
#define KS_POLLERR  0x0008
#define KS_POLLHUP  0x0010
#define KS_POLLNVAL 0x0020

struct ks_host_pollfd {
    int32_t fd;
    uint16_t events;
    uint16_t revents;
};

/* Host-neutral stat result. The library converts it to the target Linux ABI
   struct stat (x86_64/AArch64/RISC-V layouts differ in padding and field order). */
struct ks_host_stat {
    uint64_t dev;
    uint64_t ino;
    uint64_t nlink;
    uint32_t mode;
    uint32_t uid;
    uint32_t gid;
    uint64_t rdev;
    int64_t size;
    int64_t blksize;
    int64_t blocks;
    int64_t atime_sec;
    uint64_t atime_nsec;
    int64_t mtime_sec;
    uint64_t mtime_nsec;
    int64_t ctime_sec;
    uint64_t ctime_nsec;
};

/* Host-neutral timespec for utimensat (Linux timespec layout, 64-bit fields). */
struct ks_host_timespec {
    int64_t tv_sec;
    int64_t tv_nsec;
};

/* Host-neutral statfs result; the library converts it to the target ABI.
   Field order matches the x86_64/asm-generic `struct statfs` (120 bytes). */
struct ks_host_statfs {
    int64_t f_type;
    int64_t f_bsize;
    uint64_t f_blocks;
    uint64_t f_bfree;
    uint64_t f_bavail;
    uint64_t f_files;
    uint64_t f_ffree;
    int32_t f_fsid[2];
    int64_t f_namelen;
    int64_t f_frsize;
    int64_t f_flags;
    int64_t f_spare[4];
};

/* mount(2) flags used by the host-backed mount interface. */
#define KS_MS_RDONLY   0x0001ULL
#define KS_MS_SILENT   0x8000ULL
#define KS_MS_MGC_VAL  0xC0ED0000ULL

struct ks_host_file_ops {
    /* Path/fd calls. Return fd/bytes/length or negative Linux errno. */
    int64_t (*openat)(int dirfd, const char *path, int flags, int mode);
    int64_t (*close)(int fd);
    int64_t (*read)(int fd, void *kbuf, uint64_t len);
    int64_t (*write)(int fd, const void *kbuf, uint64_t len);
    int64_t (*lseek)(int fd, int64_t offset, int whence);

    int64_t (*fstat)(int fd, struct ks_host_stat *out);
    int64_t (*newfstatat)(int dirfd, const char *path, struct ks_host_stat *out, int flags);

    /* getcwd 返回包含结尾 NUL 的字节数；空间不足返回 -ERANGE。 */
    int64_t (*getcwd)(char *buf, uint64_t size);
    int64_t (*chdir)(const char *path);
    int64_t (*faccessat)(int dirfd, const char *path, int mode, int flags);

    int64_t (*unlinkat)(int dirfd, const char *path, int flags);
    int64_t (*mkdirat)(int dirfd, const char *path, int mode);
    int64_t (*renameat2)(int olddirfd, const char *oldpath, int newdirfd, const char *newpath, int flags);

    int64_t (*ftruncate)(int fd, int64_t length);
    int64_t (*fsync)(int fd);
    int64_t (*fdatasync)(int fd);

    int64_t (*dup)(int oldfd);
    int64_t (*dup3)(int oldfd, int newfd, int flags);

    /* fcntl implements FD_CLOEXEC/O_APPEND/O_NONBLOCK and F_DUPFD*.
       getdents64 fills a kernel buffer with Linux dirent64 records and
       maintains the directory position on the host fd. */
    int64_t (*fcntl)(int fd, int cmd, uint64_t arg);
    int64_t (*getdents64)(int fd, void *kbuf, uint64_t count);

    /* eventfd2 returns a new host fd or negative errno. */
    int64_t (*eventfd2)(uint32_t initval, int flags);

    /* TTY ioctl. kbuf is a kernel buffer for TCGETS/TCSETS*,
       TIOCGWINSZ/TIOCSWINSZ, and (optionally) TIOCGPGRP/TIOCSPGRP.
       Unsupported requests should return -ENOTTY. */
    int64_t (*ioctl)(int fd, uint32_t request, void *kbuf, uint64_t len);

    /* epoll_create1 returns a new host fd. epoll_ctl updates interest entries.
       epoll_pwait fills events and waits for timeout_ms (< 0 = infinite). */
    int64_t (*epoll_create1)(int flags);
    int64_t (*epoll_ctl)(int epfd, int op, int fd, uint32_t events, uint64_t data);
    int64_t (*epoll_pwait)(int epfd, struct ks_host_epoll_event *events, int maxevents, int timeout_ms);

    /* pipe2 creates two host fds and writes them to the kernel int[2] array.
       poll checks the host fd table; timeout_ms < 0 waits without a deadline.
       Return number of fds with non-zero revents, or negative errno. */
    int64_t (*pipe2)(int fds[2], int flags);
    int64_t (*poll)(struct ks_host_pollfd *fds, uint32_t nfds, int timeout_ms);

    /* Stage 10A: file metadata, links, statfs and utimensat.  A NULL op
       returns ENOSYS from its handler; linkat historically returns EPERM so
       userland such as dropbear keeps its fallback behavior. */
    int64_t (*readlinkat)(int dirfd, const char *path, char *buf,
                          uint64_t len);
    int64_t (*mknodat)(int dirfd, const char *path, int mode, uint64_t dev);
    int64_t (*chmodat)(int dirfd, const char *path, int mode, int flags);
    int64_t (*fchmod)(int fd, int mode);
    int64_t (*chownat)(int dirfd, const char *path, uint32_t uid,
                       uint32_t gid, int flags);
    int64_t (*fchown)(int fd, uint32_t uid, uint32_t gid);
    int64_t (*utimensat)(int dirfd, const char *path,
                         const struct ks_host_timespec *times,
                         int flags);
    int64_t (*statfs)(const char *path, struct ks_host_statfs *out);
    int64_t (*fstatfs)(int fd, struct ks_host_statfs *out);
    int64_t (*linkat)(int olddirfd, const char *oldpath, int newdirfd,
                      const char *newpath, int flags);
    int64_t (*symlinkat)(const char *target, int newdirfd,
                         const char *linkpath);

    /* mount(2)/umount2(2). Paths and fstype are kernel strings; fstype may
       be NULL. flags are the raw Linux mount flags. The data argument is
       intentionally not passed because native mount(2) ignores it. */
    int64_t (*mount)(const char *source, const char *target,
                     const char *fstype, uint64_t flags);
    int64_t (*umount2)(const char *target, int flags);
};

void ks_set_file_ops(const struct ks_host_file_ops *ops);

/*
   Host-backed network port used by the Linux socket syscall frontend.
   Addresses are copied by the library into canonical Linux sockaddr buffers;
   data pointers always refer to kernel buffers owned by the library.
*/
struct ks_host_net_ops {
    int (*socket)(int domain, int type, int protocol);
    int (*socketpair)(int domain, int type, int protocol, int fds[2]);
    int (*bind)(int fd, const void *addr, uint32_t len);
    int (*listen)(int fd, int backlog);
    int (*accept)(int fd, void *addr, uint32_t *len, int flags);
    int (*connect)(int fd, const void *addr, uint32_t len);
    int (*sendto)(int fd, const void *buf, uint64_t len, int flags, const void *addr, uint32_t addrlen);
    int (*recvfrom)(int fd, void *buf, uint64_t len, int flags, void *addr, uint32_t *addrlen);
    int (*shutdown)(int fd, int how);
    int (*getsockname)(int fd, void *addr, uint32_t *len);
    int (*getpeername)(int fd, void *addr, uint32_t *len);
    int (*setsockopt)(int fd, int level, int optname, const void *optval, uint32_t optlen);
    int (*getsockopt)(int fd, int level, int optname, void *optval, uint32_t *optlen);

    /* SCM_RIGHTS style fd passing between sockets in the same host process
       (same fd table).  send_fds attaches fds to the next message; recv_fds
       returns data and the attached fds. */
    int (*send_fds)(int fd, const void *buf, uint64_t len, int flags, const int *fds, uint32_t nfds);
    int (*recv_fds)(int fd, void *buf, uint64_t len, int flags, void *addr, uint32_t *addrlen, int *fds,
                    uint32_t *nfds);
};

void ks_set_net_ops(const struct ks_host_net_ops *ops);

/* 库内部和宿主都可使用的内存信息/布局辅助函数。 */
uint64_t ks_total_pages(void);
uint64_t ks_free_pages(void);
uint64_t ks_page_size(void);
uint64_t ks_sigret_page(void);
void *ks_alloc(uint64_t size);
void ks_free(void *ptr);

/* 库内部和宿主都可使用的系统辅助函数。未注册时返回 0 / 无操作 / -ENOSYS。 */
uint64_t ks_monotonic_ns(void);
uint64_t ks_uptime_ms(void);
void ks_delay_ms(uint32_t ms);
uint32_t ks_current_cpu(void);
uint32_t ks_cpu_count(void);
void ks_syscall_latency(uint64_t duration_ns, uint32_t syscall_nr);
int ks_reboot(void);
int ks_shutdown(void);

/* 任务能力探测：供 host-backed core 在缺少对应 op 时返回 -ENOSYS。 */
bool ks_task_identity_available(void);
bool ks_task_tls_available(void);
bool ks_task_cpu_times_available(void);

/* 库内部和宿主都可使用的 task 辅助函数。未注册时返回 0 / 空操作 / -ENOSYS。 */
uint32_t ks_current_pid(void);
uint32_t ks_current_tid(void);
uint32_t ks_current_ppid(void);
uint32_t ks_current_uid(void);
uint32_t ks_current_euid(void);
uint32_t ks_current_gid(void);
uint32_t ks_current_egid(void);
int ks_set_current_ids(uint32_t uid, uint32_t euid,
                       uint32_t gid, uint32_t egid);
int ks_setpgid(int pid, int pgid);
int ks_getpgid(int pid, uint32_t *pgid);
int ks_getsid(int pid, uint32_t *sid);
int ks_setsid(uint32_t *sid);
int ks_getgroups(uint32_t *groups, uint32_t capacity, uint32_t *count);
int ks_setgroups(const uint32_t *groups, uint32_t count);
bool ks_current_is_user_process(void);
uint32_t ks_process_count(void);
uint64_t ks_current_fs_base(void);
int ks_set_current_fs_base(uint64_t fs_base);
void ks_current_cpu_times(uint64_t *utime_ns, uint64_t *stime_ns);
void ks_exit_current(int status);
void ks_exit_current_signal(int sig);
int ks_yield_current(void);
int ks_sleep_until_ns(uint64_t deadline_ns);
int ks_clone_current(uint64_t flags, uint64_t child_stack,
                     uint64_t parent_tidptr, uint64_t tls,
                     uint64_t child_tidptr, void *frame);
int ks_wait_child(int pid, int options, int *exit_code,
                  int *exit_signal, uint64_t *utime_ns,
                  uint64_t *stime_ns);
uint32_t ks_set_tid_address(uint64_t uaddr);
void ks_exit_group_current(int status);
int ks_exec_current(int dirfd, const char *path, uint64_t flags,
                    char *const argv[], char *const envp[], void *frame);
struct ks_host_signal_state *ks_signal_state(void);
int ks_send_signal(int pid, int tid, int sig);
int ks_futex_wait(uint64_t uaddr, uint32_t expected, uint64_t deadline_ns);
int ks_futex_wake(uint64_t uaddr, int count);
struct ks_host_task_policy *ks_task_policy(void);
struct ks_host_task_policy *ks_task_policy_by_pid(int pid,
                                                   uint32_t *uid,
                                                   uint32_t *euid);
uint64_t ks_signal_mask_get(void);
void ks_signal_mask_set(uint64_t mask);
uint64_t ks_signal_saved_mask_get(void);
void ks_signal_saved_mask_set(uint64_t mask);

/* 日志/控制台入口。 */
void ks_log_printf(uint32_t level, uint64_t module, const char *fmt, ...);
int ks_log_format(char *buf, int size, const char *fmt, ...);
int ks_log_write(const char *buf, uint64_t len);

#endif /* KS_HOST_H */
