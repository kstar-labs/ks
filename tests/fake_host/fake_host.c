/*
   SPDX-License-Identifier: MIT

   Stage 5 fake host and smoke test.

   This file is compiled freestanding with the library's host type contract and
   links against the library's host ops. It drives ks_handler() with raw
   x86_64 syscall numbers and synthetic trap frames.
*/
#include "ks.h"
#include "fs/kernel_stat.h"
#include "linux/syscall_trace.h"
#include "ks_string.h"

extern void fake_platform_vprintf(const char *fmt, ks_va_list ap);
extern int fake_platform_vformat(char *buf, int size, const char *fmt, ks_va_list ap);
extern void fake_platform_printf(const char *fmt, ...);
extern void fake_platform_do_exit(int status);
extern int fake_platform_capture_exit(void (*fn)(void), int *status);

#define FAKE_UMEM_SIZE 4096U
#define FAKE_PID       4242U
#define FAKE_TID       4243U
#define FAKE_PPID      1U
#define FAKE_UID       1000U
#define FAKE_EUID      0U
#define FAKE_GID       1000U
#define FAKE_EGID      2000U
#define FAKE_PROCESSES 7U

static uint8_t g_umem[FAKE_UMEM_SIZE] __attribute__((aligned(64)));
static struct ks_host_signal_state g_signal;
static struct ks_host_task_policy g_task_policy = {
    .rlimits = { [7] = { 1024U, 1024U * 1024U } },
    .umask = 0022U,
};
static uint64_t g_fs_base = 0x11110000ULL;
static int g_futex_wait_calls;
static int g_futex_wake_calls;
static uint64_t g_futex_last_uaddr;
static uint32_t g_futex_last_expected;
static uint64_t g_futex_last_deadline;
static int g_futex_waiting;
static int g_mount_calls;
static int g_umount_calls;
static char g_mount_source[64];
static char g_mount_target[64];
static char g_mount_fstype[32];
static uint64_t g_mount_flags;
static char g_umount_target[64];
static int g_umount_flags;
static bool g_poll_expect_unblocked;
static bool g_poll_saw_unblocked;
static uint64_t g_yield_count;
static uint64_t g_latency_calls;
static uint64_t g_log_calls;
static uint8_t g_console[1024];
static uint64_t g_console_len;
static struct ks_host_termios g_fake_termios;
static struct ks_host_winsize g_fake_winsize = {
    .ws_row = 24U,
    .ws_col = 80U,
    .ws_xpixel = 0U,
    .ws_ypixel = 0U,
};

static int g_checks;
static int g_failures;

#define CHECK(cond) \
    do { \
        g_checks++; \
        if (!(cond)) { \
            g_failures++; \
            fake_platform_printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        } \
    } while (0)

/* ── host memory ops ─────────────────────────────────────────────── */

static bool umem_range(const void *ptr, uint64_t len)
{
    uintptr_t addr;
    uintptr_t base;
    uint64_t offset;

    if (len == 0)
        return true;
    if (ptr == NULL)
        return false;

    addr = (uintptr_t)ptr;
    base = (uintptr_t)g_umem;
    if (addr < base)
        return false;
    offset = (uint64_t)(addr - base);
    if (offset > FAKE_UMEM_SIZE)
        return false;
    return len <= (uint64_t)FAKE_UMEM_SIZE - offset;
}

static int host_copy_from_user(void *kdst, const void *usrc, uint64_t len)
{
    if (!umem_range(usrc, len))
        return -1;
    if (len != 0)
        memcpy(kdst, usrc, (size_t)len);
    return 0;
}

static int host_copy_to_user(void *udst, const void *ksrc, uint64_t len)
{
    if (!umem_range(udst, len))
        return -1;
    if (len != 0)
        memcpy(udst, ksrc, (size_t)len);
    return 0;
}

static int host_copy_string_from_user(const char *usrc, char *kdst, int maxlen)
{
    int i;

    if (maxlen <= 0 || usrc == NULL)
        return -1;
    for (i = 0; i < maxlen; i++) {
        if (!umem_range(usrc + i, 1))
            return -1;
        kdst[i] = usrc[i];
        if (usrc[i] == '\0')
            return i + 1;
    }
    kdst[maxlen - 1] = '\0';
    return -1;
}

static int host_copy_string_to_user(const char *ksrc, char *udst, int maxlen)
{
    int i;

    if (maxlen <= 0 || ksrc == NULL || udst == NULL)
        return -1;
    for (i = 0; i < maxlen; i++) {
        if (!umem_range(udst + i, 1))
            return -1;
        udst[i] = ksrc[i];
        if (ksrc[i] == '\0')
            return i + 1;
    }
    udst[maxlen - 1] = '\0';
    return -1;
}

static bool host_user_range_accessible(const void *ptr, uint64_t len)
{
    return umem_range(ptr, len);
}

static uint64_t host_total_pages(void) { return 1024U; }
static uint64_t host_free_pages(void) { return 512U; }
static uint64_t host_page_size(void) { return 4096U; }
static uint64_t host_sigret_page(void) { return 0U; }

static const struct ks_host_memory_ops g_memory_ops = {
    .copy_from_user = host_copy_from_user,
    .copy_to_user = host_copy_to_user,
    .copy_string_from_user = host_copy_string_from_user,
    .copy_string_to_user = host_copy_string_to_user,
    .user_range_accessible = host_user_range_accessible,
    .total_pages = host_total_pages,
    .free_pages = host_free_pages,
    .page_size = host_page_size,
    .sigret_page = host_sigret_page,
};

/* ── host system ops ─────────────────────────────────────────────── */

static uint64_t g_sleep_calls;
static uint64_t g_last_sleep_deadline;
static int g_sleep_interrupt;

static uint64_t host_monotonic_ns(void) { return 5000000000ULL; }
static uint64_t host_uptime_ms(void) { return 12345ULL; }
static void host_delay_ms(uint32_t ms) { (void)ms; }
static uint32_t host_current_cpu(void) { return 0U; }
static uint32_t host_cpu_count(void) { return 1U; }

static void host_syscall_latency(uint64_t duration_ns, uint32_t nr)
{
    (void)duration_ns;
    (void)nr;
    g_latency_calls++;
}

static int host_reboot(void) { return 0; }
static int host_shutdown(void) { return 0; }

static const struct ks_host_system_ops g_system_ops = {
    .monotonic_ns = host_monotonic_ns,
    .uptime_ms = host_uptime_ms,
    .delay_ms = host_delay_ms,
    .current_cpu = host_current_cpu,
    .cpu_count = host_cpu_count,
    .syscall_latency = host_syscall_latency,
    .reboot = host_reboot,
    .shutdown = host_shutdown,
};

/* ── host task ops ───────────────────────────────────────────────── */

static uint32_t host_current_pid(void) { return FAKE_PID; }
static uint32_t host_current_tid(void) { return FAKE_TID; }
static uint32_t host_current_ppid(void) { return FAKE_PPID; }
static uint32_t host_current_uid(void) { return FAKE_UID; }
static uint32_t host_current_euid(void) { return FAKE_EUID; }
static uint32_t host_current_gid(void) { return FAKE_GID; }
static uint32_t host_current_egid(void) { return FAKE_EGID; }
static bool host_current_is_user_process(void) { return true; }
static uint32_t host_process_count(void) { return FAKE_PROCESSES; }

static uint64_t host_current_fs_base(void) { return g_fs_base; }

static int host_set_current_fs_base(uint64_t fs_base)
{
    g_fs_base = fs_base;
    return 0;
}

static void host_current_cpu_times(uint64_t *utime_ns, uint64_t *stime_ns)
{
    if (utime_ns != NULL)
        *utime_ns = 1500000000ULL;
    if (stime_ns != NULL)
        *stime_ns = 250000000ULL;
}

static void host_exit_current(int status)
{
    fake_platform_do_exit(status);
}

static int host_yield_current(void)
{
    g_yield_count++;
    return 0;
}

static int host_sleep_until_ns(uint64_t deadline_ns)
{
    g_sleep_calls++;
    g_last_sleep_deadline = deadline_ns;
    if (g_sleep_interrupt) {
        g_sleep_interrupt = 0;
        return -EINTR;
    }
    return 0;
}

static struct ks_host_signal_state *host_signal_state(void)
{
    return &g_signal;
}

static uint64_t host_signal_mask_get(void)
{
    return g_signal.blocked;
}

static void host_signal_mask_set(uint64_t mask)
{
    g_signal.blocked = mask;
}

static uint64_t host_signal_saved_mask_get(void)
{
    return g_signal.saved_blocked;
}

static struct ks_host_task_policy *host_task_policy(void)
{
    return &g_task_policy;
}

static void host_signal_saved_mask_set(uint64_t mask)
{
    g_signal.saved_blocked = mask;
}

static int fake_futex_wait(uint64_t uaddr, uint32_t expected,
                           uint64_t deadline_ns)
{
    uint32_t value;

    if (uaddr < (uint64_t)(uintptr_t)g_umem ||
        uaddr + sizeof(value) > (uint64_t)(uintptr_t)(g_umem + FAKE_UMEM_SIZE))
        return -14;
    memcpy(&value, (const void *)(uintptr_t)uaddr, sizeof(value));
    g_futex_wait_calls++;
    g_futex_last_uaddr = uaddr;
    g_futex_last_expected = expected;
    g_futex_last_deadline = deadline_ns;
    if (value != expected)
        return -11;
    g_futex_waiting++;
    return 0;
}

static int fake_futex_wake(uint64_t uaddr, int count)
{
    int n;

    g_futex_wake_calls++;
    g_futex_last_uaddr = uaddr;
    if (count <= 0 || g_futex_waiting == 0)
        return 0;
    n = count < g_futex_waiting ? count : g_futex_waiting;
    g_futex_waiting -= n;
    return n;
}

static int64_t fake_mount(const char *source, const char *target,
                          const char *fstype, uint64_t flags)
{
    size_t i;

    g_mount_calls++;
    g_mount_flags = flags;
    for (i = 0U; source != NULL && source[i] != '\0' &&
                i + 1U < sizeof(g_mount_source); i++)
        g_mount_source[i] = source[i];
    g_mount_source[i] = '\0';
    for (i = 0U; target != NULL && target[i] != '\0' &&
                i + 1U < sizeof(g_mount_target); i++)
        g_mount_target[i] = target[i];
    g_mount_target[i] = '\0';
    for (i = 0U; fstype != NULL && fstype[i] != '\0' &&
                i + 1U < sizeof(g_mount_fstype); i++)
        g_mount_fstype[i] = fstype[i];
    g_mount_fstype[i] = '\0';
    return 0;
}

static int64_t fake_umount2(const char *target, int flags)
{
    size_t i;

    g_umount_calls++;
    g_umount_flags = flags;
    for (i = 0U; target != NULL && target[i] != '\0' &&
                i + 1U < sizeof(g_umount_target); i++)
        g_umount_target[i] = target[i];
    g_umount_target[i] = '\0';
    return 0;
}

static const struct ks_host_task_ops g_task_ops = {
    .current_pid = host_current_pid,
    .current_tid = host_current_tid,
    .current_ppid = host_current_ppid,
    .current_uid = host_current_uid,
    .current_euid = host_current_euid,
    .current_gid = host_current_gid,
    .current_egid = host_current_egid,
    .current_is_user_process = host_current_is_user_process,
    .process_count = host_process_count,
    .current_fs_base = host_current_fs_base,
    .set_current_fs_base = host_set_current_fs_base,
    .current_cpu_times = host_current_cpu_times,
    .exit_current = host_exit_current,
    .yield_current = host_yield_current,
    .sleep_until_ns = host_sleep_until_ns,
    .signal_state = host_signal_state,
    .signal_mask_get = host_signal_mask_get,
    .signal_mask_set = host_signal_mask_set,
    .signal_saved_mask_get = host_signal_saved_mask_get,
    .signal_saved_mask_set = host_signal_saved_mask_set,
    .task_policy = host_task_policy,
    .futex_wait = fake_futex_wait,
    .futex_wake = fake_futex_wake,
};

/* ── host log/console ops ────────────────────────────────────────── */

static void host_log_vprintf(uint32_t level, uint64_t module, const char *fmt,
                             ks_va_list ap)
{
    (void)level;
    (void)module;
    g_log_calls++;
    if (fmt != NULL)
        fake_platform_vprintf(fmt, ap);
}

static int host_log_vformat(char *buf, int size, const char *fmt,
                            ks_va_list ap)
{
    return fake_platform_vformat(buf, size, fmt, ap);
}

static int host_log_write(const char *buf, uint64_t len)
{
    if (len == 0)
        return 0;
    if (buf == NULL || len > (uint64_t)sizeof(g_console) - g_console_len)
        return -1;
    memcpy(g_console + g_console_len, buf, (size_t)len);
    g_console_len += len;
    return 0;
}

static const struct ks_host_log_ops g_log_ops = {
    .vprintf = host_log_vprintf,
    .vformat = host_log_vformat,
    .write = host_log_write,
};

/* ── host file/fd ops (Stage 7) ──────────────────────────────────── */

#define FAKE_FD_COUNT   8
#define FAKE_FILE_COUNT 24
#define FAKE_FILE_CAP   256
#define FAKE_PATH_MAX   64
#define FAKE_PIPE_COUNT 2
#define FAKE_PIPE_CAP   128
#define FAKE_EVENTFD_COUNT 2
#define FAKE_EPOLL_COUNT 2
#define FAKE_EPOLL_ITEMS 8

enum fake_fd_kind {
    FAKE_FD_FREE = 0,
    FAKE_FD_CONSOLE = 1,
    FAKE_FD_FILE = 2,
    FAKE_FD_PIPE = 3,
    FAKE_FD_EVENTFD = 4,
    FAKE_FD_EPOLL = 5,
};

struct fake_file {
    bool used;
    bool is_dir;
    bool is_symlink;
    char path[FAKE_PATH_MAX];
    uint8_t data[FAKE_FILE_CAP];
    uint64_t size;
    uint64_t ino;
    uint32_t mode;
    uint32_t uid;
    uint32_t gid;
    uint32_t nlink;
    char symlink_target[FAKE_PATH_MAX];
    int64_t atime_sec;
    uint64_t atime_nsec;
    int64_t mtime_sec;
    uint64_t mtime_nsec;
    int64_t ctime_sec;
    uint64_t ctime_nsec;
    int flags;
    int64_t offset;
};

struct fake_pipe {
    bool used;
    uint8_t data[FAKE_PIPE_CAP];
    uint32_t head;
    uint32_t tail;
    uint32_t count;
    int readers;
    int writers;
};

struct fake_eventfd {
    bool used;
    uint32_t refs;
    uint64_t counter;
    uint32_t flags;
};

struct fake_fd {
    int kind;
    int file_index;
    int flags;
    int pipe_index;
    bool pipe_write;
    int eventfd_index;
    int epoll_index;
};

static struct fake_eventfd g_eventfds[FAKE_EVENTFD_COUNT];

struct fake_epoll_item {
    int fd;
    uint32_t events;
    uint64_t data;
};

struct fake_epoll {
    bool used;
    int refs;
    int item_count;
    struct fake_epoll_item items[FAKE_EPOLL_ITEMS];
};

static struct fake_epoll g_epolls[FAKE_EPOLL_COUNT];

static struct fake_file g_files[FAKE_FILE_COUNT];
static struct fake_fd g_fds[FAKE_FD_COUNT];
static struct fake_pipe g_pipes[FAKE_PIPE_COUNT];

static bool fake_streq(const char *a, const char *b)
{
    while (*a != '\0' && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

static bool fake_startswith(const char *s, const char *prefix)
{
    while (*prefix != '\0') {
        if (*s != *prefix)
            return false;
        s++;
        prefix++;
    }
    return true;
}

static void fake_copy_name(char *dst, const char *src)
{
    size_t i = 0U;

    while (src[i] != '\0' && i + 1U < FAKE_PATH_MAX) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static struct fake_file *fake_alloc_file(const char *path, bool is_dir,
                                         bool is_symlink, uint32_t mode)
{
    struct fake_file *file = NULL;
    uint32_t perms = mode & 07777U;
    uint32_t type;

    for (int i = 0; i < FAKE_FILE_COUNT; i++) {
        if (!g_files[i].used) {
            file = &g_files[i];
            break;
        }
    }
    if (file == NULL)
        return NULL;
    memset(file, 0, sizeof(*file));
    file->used = true;
    fake_copy_name(file->path, path);
    file->ino = (uint64_t)(10 + (int)(file - g_files));
    file->is_dir = is_dir;
    file->is_symlink = is_symlink;
    if (is_dir)
        type = KS_S_IFDIR;
    else if (is_symlink)
        type = KS_S_IFLNK;
    else if ((mode & KS_S_IFMT) != 0U)
        type = mode & KS_S_IFMT;
    else
        type = KS_S_IFREG;
    if (perms == 0U)
        perms = is_dir ? 0755U : (is_symlink ? 0777U : 0644U);
    file->mode = type | perms;
    file->uid = FAKE_UID;
    file->gid = FAKE_GID;
    file->nlink = 1U;
    file->atime_sec = 1000;
    file->mtime_sec = 2000;
    file->ctime_sec = 3000;
    return file;
}

static void fake_fs_init(void)
{
    memset(g_files, 0, sizeof(g_files));
    memset(g_fds, 0, sizeof(g_fds));
    memset(g_pipes, 0, sizeof(g_pipes));
    memset(g_eventfds, 0, sizeof(g_eventfds));
    memset(g_epolls, 0, sizeof(g_epolls));
    for (int i = 0; i < 3; i++) {
        g_fds[i].kind = FAKE_FD_CONSOLE;
        g_fds[i].file_index = -1;
    }
    {
        struct fake_file *file = fake_alloc_file("/hello", false, false, 0644U);
        if (file != NULL) {
            file->ino = 2U;
            memcpy(file->data, "hello from fake ramfs\n", 22U);
            file->size = 22U;
        }
    }
    {
        struct fake_file *file = fake_alloc_file("/tmp/test", false, false, 0644U);
        if (file != NULL)
            file->ino = 3U;
    }
    {
        struct fake_file *file = fake_alloc_file("/tmp", true, false, 0755U);
        if (file != NULL)
            file->ino = 4U;
    }
}

static int fake_find_file(const char *path)
{
    for (int i = 0; i < FAKE_FILE_COUNT; i++) {
        if (g_files[i].used && fake_streq(g_files[i].path, path))
            return i;
    }
    return -1;
}

static int fake_alloc_fd(void)
{
    for (int i = 3; i < FAKE_FD_COUNT; i++) {
        if (g_fds[i].kind == FAKE_FD_FREE)
            return i;
    }
    return -1;
}

static void fake_fill_stat(const struct fake_file *file, struct ks_host_stat *out)
{
    memset(out, 0, sizeof(*out));
    out->dev = 0x1234U;
    out->ino = file->ino;
    out->nlink = file->nlink;
    out->mode = file->mode;
    out->uid = file->uid;
    out->gid = file->gid;
    if (file->is_dir)
        out->size = 0;
    else if (file->is_symlink)
        out->size = (int64_t)strlen(file->symlink_target);
    else
        out->size = (int64_t)file->size;
    out->blksize = FAKE_FILE_CAP;
    out->blocks = file->is_dir || file->is_symlink
                      ? 0
                      : (int64_t)((file->size + 511U) / 512U);
    out->atime_sec = file->atime_sec;
    out->atime_nsec = file->atime_nsec;
    out->mtime_sec = file->mtime_sec;
    out->mtime_nsec = file->mtime_nsec;
    out->ctime_sec = file->ctime_sec;
    out->ctime_nsec = file->ctime_nsec;
}

static int64_t fake_openat(int dirfd, const char *path, int flags, int mode)
{
    int file_index;
    int fd;
    struct fake_file *file;

    (void)dirfd;
    file_index = fake_find_file(path);
    if (file_index < 0) {
        struct fake_file *created;
        if ((flags & KS_O_CREAT) == 0)
            return -2; /* ENOENT */
        created = fake_alloc_file(path, false, false, (uint32_t)mode);
        if (created == NULL)
            return -28; /* ENOSPC */
        file_index = (int)(created - g_files);
    }
    file = &g_files[file_index];
    if ((flags & KS_O_TRUNC) != 0 &&
        (flags & KS_O_ACCMODE) != KS_O_RDONLY) {
        file->size = 0U;
        file->offset = 0;
    }
    file->flags = flags;
    file->offset = (flags & KS_O_APPEND) != 0 ? (int64_t)file->size : 0;
    fd = fake_alloc_fd();
    if (fd < 0)
        return -24; /* EMFILE */
    g_fds[fd].kind = FAKE_FD_FILE;
    g_fds[fd].file_index = file_index;
    g_fds[fd].flags = flags;
    return fd;
}

static struct fake_file *fake_file_from_fd(int fd)
{
    if (fd < 0 || fd >= FAKE_FD_COUNT)
        return NULL;
    if (g_fds[fd].kind != FAKE_FD_FILE)
        return NULL;
    if (g_fds[fd].file_index < 0 || g_fds[fd].file_index >= FAKE_FILE_COUNT)
        return NULL;
    return &g_files[g_fds[fd].file_index];
}

static int64_t fake_close(int fd)
{
    if (fd < 0 || fd >= FAKE_FD_COUNT || g_fds[fd].kind == FAKE_FD_FREE)
        return -9; /* EBADF */
    if (g_fds[fd].kind == FAKE_FD_PIPE) {
        struct fake_pipe *pipe = &g_pipes[g_fds[fd].pipe_index];
        if (g_fds[fd].pipe_write)
            pipe->writers--;
        else
            pipe->readers--;
        if (pipe->readers <= 0 && pipe->writers <= 0)
            pipe->used = false;
    } else if (g_fds[fd].kind == FAKE_FD_EVENTFD) {
        struct fake_eventfd *eventfd = &g_eventfds[g_fds[fd].eventfd_index];
        if (eventfd->refs > 0U)
            eventfd->refs--;
        if (eventfd->refs == 0U)
            eventfd->used = false;
    } else if (g_fds[fd].kind == FAKE_FD_EPOLL) {
        struct fake_epoll *ep = &g_epolls[g_fds[fd].epoll_index];
        if (ep->refs > 0)
            ep->refs--;
        if (ep->refs <= 0)
            ep->used = false;
    }
    g_fds[fd].kind = FAKE_FD_FREE;
    g_fds[fd].eventfd_index = -1;
    g_fds[fd].file_index = -1;
    g_fds[fd].pipe_index = -1;
    g_fds[fd].pipe_write = false;
    return 0;
}

static int64_t fake_read(int fd, void *kbuf, uint64_t len)
{
    struct fake_file *file;
    uint64_t avail;

    if (fd < 0 || fd >= FAKE_FD_COUNT || g_fds[fd].kind == FAKE_FD_FREE)
        return -9;
    if (g_fds[fd].kind == FAKE_FD_CONSOLE)
        return 0;
    if (g_fds[fd].kind == FAKE_FD_EPOLL)
        return -22;
    if (g_fds[fd].kind == FAKE_FD_PIPE) {
        struct fake_pipe *pipe = &g_pipes[g_fds[fd].pipe_index];
        if (g_fds[fd].pipe_write)
            return -9;
        if (pipe->count == 0U)
            return pipe->writers > 0 ? -11 : 0;
        if (len > pipe->count)
            len = pipe->count;
        for (uint64_t i = 0U; i < len; i++) {
            ((uint8_t *)kbuf)[i] = pipe->data[pipe->head];
            pipe->head = (pipe->head + 1U) % FAKE_PIPE_CAP;
        }
        pipe->count -= (uint32_t)len;
        return (int64_t)len;
    }
    if (g_fds[fd].kind == FAKE_FD_EVENTFD) {
        struct fake_eventfd *eventfd = &g_eventfds[g_fds[fd].eventfd_index];
        uint64_t value;

        if (len < 8U)
            return -22;
        if (eventfd->counter == 0U)
            return -11;
        if ((eventfd->flags & KS_EFD_SEMAPHORE) != 0) {
            value = 1U;
            eventfd->counter--;
        } else {
            value = eventfd->counter;
            eventfd->counter = 0U;
        }
        memcpy(kbuf, &value, sizeof(value));
        return 8;
    }
    file = &g_files[g_fds[fd].file_index];
    if (file->is_dir)
        return -21;
    if ((g_fds[fd].flags & KS_O_ACCMODE) == KS_O_WRONLY)
        return -9;
    if (file->offset < 0 || (uint64_t)file->offset >= file->size)
        return 0;
    avail = file->size - (uint64_t)file->offset;
    if (len > avail)
        len = avail;
    memcpy(kbuf, file->data + (uint64_t)file->offset, (size_t)len);
    file->offset += (int64_t)len;
    return (int64_t)len;
}

static int64_t fake_write(int fd, const void *kbuf, uint64_t len)
{
    struct fake_file *file;
    uint64_t avail;

    if (fd < 0 || fd >= FAKE_FD_COUNT || g_fds[fd].kind == FAKE_FD_FREE)
        return -9;
    if (g_fds[fd].kind == FAKE_FD_CONSOLE)
        return host_log_write((const char *)kbuf, len) < 0 ? -5 : (int64_t)len;
    if (g_fds[fd].kind == FAKE_FD_EPOLL)
        return -22;
    if (g_fds[fd].kind == FAKE_FD_PIPE) {
        struct fake_pipe *pipe = &g_pipes[g_fds[fd].pipe_index];
        uint32_t space;

        if (!g_fds[fd].pipe_write)
            return -9;
        if (pipe->readers <= 0)
            return -32; /* EPIPE */
        space = FAKE_PIPE_CAP - pipe->count;
        if (space == 0U)
            return -11; /* EAGAIN: fake host does not block */
        if (len > space)
            len = space;
        for (uint64_t i = 0U; i < len; i++) {
            pipe->data[pipe->tail] = ((const uint8_t *)kbuf)[i];
            pipe->tail = (pipe->tail + 1U) % FAKE_PIPE_CAP;
        }
        pipe->count += (uint32_t)len;
        return (int64_t)len;
    }
    if (g_fds[fd].kind == FAKE_FD_EVENTFD) {
        struct fake_eventfd *eventfd = &g_eventfds[g_fds[fd].eventfd_index];
        uint64_t value;

        if (len != 8U)
            return -22;
        memcpy(&value, kbuf, sizeof(value));
        if (value == 0U || value == UINT64_MAX)
            return -22;
        if (eventfd->counter > (UINT64_MAX - 1U) - value)
            return -11;
        eventfd->counter += value;
        return 8;
    }
    file = &g_files[g_fds[fd].file_index];
    if (file->is_dir)
        return -21;
    if ((g_fds[fd].flags & KS_O_ACCMODE) == KS_O_RDONLY)
        return -9;
    if (file->offset < 0)
        return -22;
    if ((uint64_t)file->offset > FAKE_FILE_CAP)
        return -28;
    avail = FAKE_FILE_CAP - (uint64_t)file->offset;
    if (len > avail)
        len = avail;
    memcpy(file->data + (uint64_t)file->offset, kbuf, (size_t)len);
    file->offset += (int64_t)len;
    if ((uint64_t)file->offset > file->size)
        file->size = (uint64_t)file->offset;
    return (int64_t)len;
}

static int64_t fake_lseek(int fd, int64_t offset, int whence)
{
    struct fake_file *file;
    int64_t base;
    int64_t next;

    if (fd < 0 || fd >= FAKE_FD_COUNT || g_fds[fd].kind == FAKE_FD_FREE)
        return -9;
    if (g_fds[fd].kind == FAKE_FD_CONSOLE ||
        g_fds[fd].kind == FAKE_FD_PIPE ||
        g_fds[fd].kind == FAKE_FD_EVENTFD ||
        g_fds[fd].kind == FAKE_FD_EPOLL)
        return -29; /* ESPIPE */
    file = &g_files[g_fds[fd].file_index];
    if (whence == KS_SEEK_SET)
        base = 0;
    else if (whence == KS_SEEK_CUR)
        base = file->offset;
    else if (whence == KS_SEEK_END)
        base = (int64_t)file->size;
    else
        return -22;
    next = base + offset;
    if (next < 0)
        return -22;
    file->offset = next;
    return next;
}

static int64_t fake_ftruncate(int fd, int64_t length)
{
    struct fake_file *file;

    if (fd < 0 || fd >= FAKE_FD_COUNT || g_fds[fd].kind != FAKE_FD_FILE)
        return -9; /* EBADF */
    file = &g_files[g_fds[fd].file_index];
    if (file->is_dir)
        return -22; /* EINVAL */
    if ((g_fds[fd].flags & KS_O_ACCMODE) == KS_O_RDONLY)
        return -22;
    if (length < 0 || (uint64_t)length > FAKE_FILE_CAP)
        return -22;
    if ((uint64_t)length > file->size)
        memset(file->data + file->size, 0, (size_t)((uint64_t)length - file->size));
    file->size = (uint64_t)length;
    return 0;
}

static int64_t fake_fsync(int fd)
{
    if (fd < 0 || fd >= FAKE_FD_COUNT || g_fds[fd].kind == FAKE_FD_FREE)
        return -9; /* EBADF */
    return 0;
}

static int64_t fake_fstat(int fd, struct ks_host_stat *out)
{
    if (fd < 0 || fd >= FAKE_FD_COUNT || g_fds[fd].kind == FAKE_FD_FREE)
        return -9;
    if (g_fds[fd].kind == FAKE_FD_CONSOLE) {
        memset(out, 0, sizeof(*out));
        out->dev = 0x1234U;
        out->ino = 1U;
        out->nlink = 1U;
        out->mode = KS_S_IFCHR | 0600U;
        out->uid = FAKE_UID;
        out->gid = FAKE_GID;
        out->blksize = 0;
        return 0;
    }
    if (g_fds[fd].kind == FAKE_FD_PIPE) {
        memset(out, 0, sizeof(*out));
        out->dev = 0x1234U;
        out->ino = (uint64_t)(100 + g_fds[fd].pipe_index);
        out->nlink = 1U;
        out->mode = KS_S_IFIFO | 0600U;
        out->uid = FAKE_UID;
        out->gid = FAKE_GID;
        return 0;
    }
    if (g_fds[fd].kind == FAKE_FD_EVENTFD) {
        memset(out, 0, sizeof(*out));
        out->dev = 0x1234U;
        out->ino = (uint64_t)(200 + g_fds[fd].eventfd_index);
        out->nlink = 1U;
        out->mode = KS_S_IFIFO | 0600U;
        out->uid = FAKE_UID;
        out->gid = FAKE_GID;
        return 0;
    }
    if (g_fds[fd].kind == FAKE_FD_EPOLL) {
        memset(out, 0, sizeof(*out));
        out->dev = 0x1234U;
        out->ino = (uint64_t)(300 + g_fds[fd].epoll_index);
        out->nlink = 1U;
        out->mode = KS_S_IFIFO | 0600U;
        out->uid = FAKE_UID;
        out->gid = FAKE_GID;
        return 0;
    }
    fake_fill_stat(&g_files[g_fds[fd].file_index], out);
    return 0;
}

static int64_t fake_newfstatat(int dirfd, const char *path,
                               struct ks_host_stat *out, int flags)
{
    int file_index;

    (void)dirfd;
    (void)flags;
    file_index = fake_find_file(path);
    if (file_index < 0)
        return -2;
    fake_fill_stat(&g_files[file_index], out);
    return 0;
}

static bool fake_direct_child(const char *dir, const char *path,
                              const char **name, size_t *name_len)
{
    size_t dlen = strlen(dir);

    if (dlen == 0U || path[0] != '/')
        return false;
    if (dlen == 1U && dir[0] == '/') {
        if (path[1] == '\0')
            return false;
        *name = path + 1;
    } else {
        if (!fake_startswith(path, dir) || path[dlen] != '/')
            return false;
        *name = path + dlen + 1U;
        if (**name == '\0')
            return false;
    }
    for (const char *p = *name; *p != '\0'; p++) {
        if (*p == '/')
            return false;
    }
    *name_len = strlen(*name);
    return true;
}

static bool fake_dirent_put(uint8_t *buf, uint64_t count, uint64_t *used,
                            uint64_t ino, uint8_t type, const char *name,
                            size_t name_len)
{
    uint64_t reclen = KS_DIRENT64_RECLEN(name_len);
    struct ks_host_dirent64 *de;

    if (reclen > count || *used > count - reclen)
        return false;
    de = (struct ks_host_dirent64 *)(void *)(buf + *used);
    de->d_ino = ino;
    de->d_off = (int64_t)(*used + reclen);
    de->d_reclen = (uint16_t)reclen;
    de->d_type = type;
    memcpy(de->d_name, name, name_len);
    de->d_name[name_len] = '\0';
    if (reclen > KS_DIRENT64_HEADER_SIZE + name_len + 1U) {
        memset(de->d_name + name_len + 1U, 0,
               (size_t)(reclen - KS_DIRENT64_HEADER_SIZE -
                        name_len - 1U));
    }
    *used += reclen;
    return true;
}

static int64_t fake_getdents64(int fd, void *kbuf, uint64_t count)
{
    struct fake_file *dir;
    const char *names[FAKE_FILE_COUNT + 2U];
    uint64_t inos[FAKE_FILE_COUNT + 2U];
    uint8_t types[FAKE_FILE_COUNT + 2U];
    size_t lens[FAKE_FILE_COUNT + 2U];
    size_t n = 0U;
    uint64_t used = 0U;
    uint64_t pos;

    if (fd < 0 || fd >= FAKE_FD_COUNT || g_fds[fd].kind == FAKE_FD_FREE)
        return -9;
    if (g_fds[fd].kind != FAKE_FD_FILE)
        return -20;
    dir = &g_files[g_fds[fd].file_index];
    if (!dir->is_dir)
        return -20;
    if (kbuf == NULL)
        return -14;
    if (count == 0U)
        return -22;

    names[n] = ".";
    inos[n] = dir->ino;
    types[n] = KS_DT_DIR;
    lens[n] = 1U;
    n++;
    names[n] = "..";
    inos[n] = 1U;
    types[n] = KS_DT_DIR;
    lens[n] = 2U;
    n++;

    for (int i = 0; i < FAKE_FILE_COUNT; i++) {
        const char *name;
        size_t name_len;

        if (!g_files[i].used ||
            !fake_direct_child(dir->path, g_files[i].path, &name, &name_len))
            continue;
        names[n] = name;
        inos[n] = g_files[i].ino;
        types[n] = g_files[i].is_dir ? KS_DT_DIR
                                     : KS_DT_REG;
        lens[n] = name_len;
        n++;
    }

    pos = (uint64_t)dir->offset;
    if ((int64_t)pos < 0)
        return -22;
    if (pos > n)
        pos = n;
    while (pos < n) {
        uint64_t reclen = KS_DIRENT64_RECLEN(lens[pos]);
        if (reclen > count || used > count - reclen) {
            if (used == 0U)
                return -22;
            break;
        }
        (void)fake_dirent_put((uint8_t *)kbuf, count, &used, inos[pos],
                              types[pos], names[pos], lens[pos]);
        pos++;
    }
    dir->offset = (int64_t)pos;
    return (int64_t)used;
}

static int64_t fake_getcwd(char *buf, uint64_t size)
{
    if (size < 2U)
        return -34; /* ERANGE */
    buf[0] = '/';
    buf[1] = '\0';
    return 2;
}

static int64_t fake_mkdirat(int dirfd, const char *path, int mode)
{
    (void)dirfd;
    if (path == NULL)
        return -2;
    if (fake_find_file(path) >= 0)
        return -17; /* EEXIST */
    if (fake_alloc_file(path, true, false, (uint32_t)mode) == NULL)
        return -28; /* ENOSPC */
    return 0;
}

static int64_t fake_pipe2(int fds[2], int flags)
{
    int pipe_index = -1;
    int rfd;
    int wfd;

    if ((flags & ~(KS_O_CLOEXEC | KS_O_NONBLOCK | KS_O_DIRECT)) != 0)
        return -22;
    for (int i = 0; i < FAKE_PIPE_COUNT; i++) {
        if (!g_pipes[i].used) {
            pipe_index = i;
            break;
        }
    }
    if (pipe_index < 0)
        return -24;
    rfd = fake_alloc_fd();
    if (rfd < 0)
        return -24;
    g_fds[rfd].kind = FAKE_FD_PIPE;
    g_fds[rfd].file_index = -1;
    g_fds[rfd].pipe_index = pipe_index;
    g_fds[rfd].pipe_write = false;
    g_fds[rfd].flags = flags | KS_O_RDONLY;
    wfd = fake_alloc_fd();
    if (wfd < 0) {
        g_fds[rfd].kind = FAKE_FD_FREE;
        return -24;
    }
    g_fds[wfd].kind = FAKE_FD_PIPE;
    g_fds[wfd].file_index = -1;
    g_fds[wfd].pipe_index = pipe_index;
    g_fds[wfd].pipe_write = true;
    g_fds[wfd].flags = flags | KS_O_WRONLY;
    memset(&g_pipes[pipe_index], 0, sizeof(g_pipes[pipe_index]));
    g_pipes[pipe_index].used = true;
    g_pipes[pipe_index].readers = 1;
    g_pipes[pipe_index].writers = 1;
    fds[0] = rfd;
    fds[1] = wfd;
    return 0;
}

static int64_t fake_poll(struct ks_host_pollfd *fds, uint32_t nfds,
                         int timeout_ms)
{
    int ready = 0;

    (void)timeout_ms;
    if (g_poll_expect_unblocked) {
        g_poll_saw_unblocked = g_signal.blocked == 0U;
        g_poll_expect_unblocked = false;
        return -4; /* EINTR */
    }
    for (uint32_t i = 0U; i < nfds; i++) {
        int fd = fds[i].fd;
        uint16_t events = fds[i].events;
        uint16_t revents = 0U;

        if (fd < 0)
            revents = 0U;
        else if (fd >= FAKE_FD_COUNT || g_fds[fd].kind == FAKE_FD_FREE)
            revents = KS_POLLNVAL;
        else if (g_fds[fd].kind == FAKE_FD_CONSOLE)
            revents = events & (KS_POLLIN | KS_POLLOUT);
        else if (g_fds[fd].kind == FAKE_FD_FILE)
            revents = events & (KS_POLLIN | KS_POLLOUT);
        else if (g_fds[fd].kind == FAKE_FD_PIPE) {
            struct fake_pipe *pipe = &g_pipes[g_fds[fd].pipe_index];
            if (g_fds[fd].pipe_write) {
                if (pipe->readers <= 0)
                    revents |= KS_POLLERR;
                else if (pipe->count < FAKE_PIPE_CAP)
                    revents |= events & KS_POLLOUT;
            } else {
                if (pipe->count > 0U)
                    revents |= events & KS_POLLIN;
                if (pipe->writers <= 0)
                    revents |= KS_POLLHUP | (events & KS_POLLIN);
            }
        } else if (g_fds[fd].kind == FAKE_FD_EVENTFD) {
            struct fake_eventfd *eventfd = &g_eventfds[g_fds[fd].eventfd_index];
            if (eventfd->counter > 0U)
                revents |= events & KS_POLLIN;
            if (eventfd->counter < UINT64_MAX - 1U)
                revents |= events & KS_POLLOUT;
        }
        fds[i].revents = revents;
        if (revents != 0U)
            ready++;
    }
    return ready;
}

static int64_t fake_dupfd(int oldfd, int minfd, bool cloexec)
{
    int newfd = -1;

    if (minfd < 0 || minfd >= FAKE_FD_COUNT)
        return -22;
    for (int i = minfd; i < FAKE_FD_COUNT; i++) {
        if (g_fds[i].kind == FAKE_FD_FREE) {
            newfd = i;
            break;
        }
    }
    if (newfd < 0)
        return -24;
    if (g_fds[oldfd].kind == FAKE_FD_PIPE) {
        struct fake_pipe *pipe = &g_pipes[g_fds[oldfd].pipe_index];
        if (g_fds[oldfd].pipe_write)
            pipe->writers++;
        else
            pipe->readers++;
    } else if (g_fds[oldfd].kind == FAKE_FD_EVENTFD) {
        g_eventfds[g_fds[oldfd].eventfd_index].refs++;
    } else if (g_fds[oldfd].kind == FAKE_FD_EPOLL) {
        g_epolls[g_fds[oldfd].epoll_index].refs++;
    }
    g_fds[newfd] = g_fds[oldfd];
    g_fds[newfd].flags &= ~KS_O_CLOEXEC;
    if (cloexec)
        g_fds[newfd].flags |= KS_O_CLOEXEC;
    return newfd;
}

static int64_t fake_eventfd2(uint32_t initval, int flags)
{
    int eventfd_index = -1;
    int fd;

    if ((flags & ~(KS_EFD_SEMAPHORE | KS_EFD_NONBLOCK |
                   KS_EFD_CLOEXEC)) != 0)
        return -22;
    for (int i = 0; i < FAKE_EVENTFD_COUNT; i++) {
        if (!g_eventfds[i].used) {
            eventfd_index = i;
            break;
        }
    }
    if (eventfd_index < 0)
        return -24;
    fd = fake_alloc_fd();
    if (fd < 0)
        return -24;
    g_eventfds[eventfd_index].used = true;
    g_eventfds[eventfd_index].refs = 1U;
    g_eventfds[eventfd_index].counter = initval;
    g_eventfds[eventfd_index].flags =
        (uint32_t)flags & KS_EFD_SEMAPHORE;
    g_fds[fd].kind = FAKE_FD_EVENTFD;
    g_fds[fd].file_index = -1;
    g_fds[fd].flags = KS_O_RDWR |
                      (flags & (KS_EFD_NONBLOCK |
                                KS_EFD_CLOEXEC));
    g_fds[fd].eventfd_index = eventfd_index;
    return fd;
}

static int64_t fake_fcntl(int fd, int cmd, uint64_t arg)
{
    if (fd < 0 || fd >= FAKE_FD_COUNT || g_fds[fd].kind == FAKE_FD_FREE)
        return -9;
    switch (cmd) {
    case KS_F_DUPFD:
        return fake_dupfd(fd, (int)arg, false);
    case KS_F_DUPFD_CLOEXEC:
        return fake_dupfd(fd, (int)arg, true);
    case KS_F_GETFD:
        return (g_fds[fd].flags & KS_O_CLOEXEC) != 0
                   ? KS_FD_CLOEXEC
                   : 0;
    case KS_F_SETFD:
        if ((arg & KS_FD_CLOEXEC) != 0)
            g_fds[fd].flags |= KS_O_CLOEXEC;
        else
            g_fds[fd].flags &= ~KS_O_CLOEXEC;
        return 0;
    case KS_F_GETFL:
        return g_fds[fd].flags &
               (KS_O_ACCMODE | KS_O_APPEND |
                KS_O_NONBLOCK | KS_O_ASYNC |
                KS_O_DIRECT | KS_O_NOATIME |
                KS_O_DSYNC | KS_O_SYNC |
                KS_O_LARGEFILE);
    case KS_F_SETFL: {
        int keep = g_fds[fd].flags & ~(KS_O_APPEND |
                                       KS_O_NONBLOCK);
        int add = (int)arg & (KS_O_APPEND |
                              KS_O_NONBLOCK);
        g_fds[fd].flags = keep | add;
        return 0;
    }
    default:
        return -22;
    }
}

static int64_t fake_ioctl(int fd, uint32_t request, void *kbuf,
                          uint64_t len)
{
    if (fd < 0 || fd >= FAKE_FD_COUNT || g_fds[fd].kind == FAKE_FD_FREE)
        return -9;
    if (g_fds[fd].kind != FAKE_FD_CONSOLE)
        return -25;
    if (kbuf == NULL)
        return -14;
    switch (request) {
    case KS_TCGETS:
        if (len < sizeof(g_fake_termios))
            return -22;
        memcpy(kbuf, &g_fake_termios, sizeof(g_fake_termios));
        return 0;
    case KS_TCSETS:
    case KS_TCSETSW:
    case KS_TCSETSF:
        if (len < sizeof(g_fake_termios))
            return -22;
        memcpy(&g_fake_termios, kbuf, sizeof(g_fake_termios));
        return 0;
    case KS_TIOCGWINSZ:
        if (len < sizeof(g_fake_winsize))
            return -22;
        memcpy(kbuf, &g_fake_winsize, sizeof(g_fake_winsize));
        return 0;
    case KS_TIOCSWINSZ:
        if (len < sizeof(g_fake_winsize))
            return -22;
        memcpy(&g_fake_winsize, kbuf, sizeof(g_fake_winsize));
        return 0;
    default:
        return -25;
    }
}

static int64_t fake_epoll_create1(int flags)
{
    int epoll_index = -1;
    int fd;

    if ((flags & ~KS_EPOLL_CLOEXEC) != 0)
        return -22;
    for (int i = 0; i < FAKE_EPOLL_COUNT; i++) {
        if (!g_epolls[i].used) {
            epoll_index = i;
            break;
        }
    }
    if (epoll_index < 0)
        return -24;
    fd = fake_alloc_fd();
    if (fd < 0)
        return -24;
    g_epolls[epoll_index].used = true;
    g_epolls[epoll_index].refs = 1;
    g_epolls[epoll_index].item_count = 0;
    g_fds[fd].kind = FAKE_FD_EPOLL;
    g_fds[fd].file_index = -1;
    g_fds[fd].flags = flags;
    g_fds[fd].epoll_index = epoll_index;
    return fd;
}

static int64_t fake_epoll_ctl(int epfd, int op, int fd, uint32_t events,
                              uint64_t data)
{
    struct fake_epoll *ep;
    int found = -1;

    if (epfd < 0 || epfd >= FAKE_FD_COUNT ||
        g_fds[epfd].kind != FAKE_FD_EPOLL)
        return -9;
    ep = &g_epolls[g_fds[epfd].epoll_index];
    if (fd < 0 || fd >= FAKE_FD_COUNT || g_fds[fd].kind == FAKE_FD_FREE)
        return -9;
    if (fd == epfd || g_fds[fd].kind == FAKE_FD_EPOLL)
        return -22;
    for (int i = 0; i < ep->item_count; i++) {
        if (ep->items[i].fd == fd) {
            found = i;
            break;
        }
    }
    switch (op) {
    case KS_EPOLL_CTL_ADD:
        if (found >= 0)
            return -17;
        if (ep->item_count >= FAKE_EPOLL_ITEMS)
            return -12;
        ep->items[ep->item_count].fd = fd;
        ep->items[ep->item_count].events = events;
        ep->items[ep->item_count].data = data;
        ep->item_count++;
        return 0;
    case KS_EPOLL_CTL_DEL:
        if (found < 0)
            return -2;
        ep->items[found] = ep->items[--ep->item_count];
        return 0;
    case KS_EPOLL_CTL_MOD:
        if (found < 0)
            return -2;
        ep->items[found].events = events;
        ep->items[found].data = data;
        return 0;
    default:
        return -22;
    }
}

static int64_t fake_epoll_pwait(int epfd,
                                struct ks_host_epoll_event *events,
                                int maxevents, int timeout_ms)
{
    struct fake_epoll *ep;
    struct ks_host_pollfd pfds[FAKE_EPOLL_ITEMS];
    int count = 0;

    if (epfd < 0 || epfd >= FAKE_FD_COUNT ||
        g_fds[epfd].kind != FAKE_FD_EPOLL)
        return -9;
    ep = &g_epolls[g_fds[epfd].epoll_index];
    if (maxevents <= 0 || events == NULL)
        return -22;
    for (int i = 0; i < ep->item_count; i++) {
        uint16_t pevents = 0U;

        if ((ep->items[i].events & KS_EPOLLIN) != 0U)
            pevents |= KS_POLLIN;
        if ((ep->items[i].events & KS_EPOLLOUT) != 0U)
            pevents |= KS_POLLOUT;
        pfds[i].fd = ep->items[i].fd;
        pfds[i].events = pevents;
        pfds[i].revents = 0U;
    }
    {
        int64_t poll_rc = fake_poll(pfds, (uint32_t)ep->item_count,
                                    timeout_ms);

        if (poll_rc < 0)
            return poll_rc;
    }
    for (int i = 0; i < ep->item_count && count < maxevents; i++) {
        uint16_t rev = pfds[i].revents;
        uint32_t ready = 0U;
        uint32_t matched;

        if ((rev & KS_POLLIN) != 0U)
            ready |= KS_EPOLLIN;
        if ((rev & KS_POLLOUT) != 0U)
            ready |= KS_EPOLLOUT;
        if ((rev & (KS_POLLERR | KS_POLLNVAL)) != 0U)
            ready |= KS_EPOLLERR;
        if ((rev & KS_POLLHUP) != 0U)
            ready |= KS_EPOLLHUP;
        matched = (ready & ep->items[i].events) |
                  (ready & (KS_EPOLLERR |
                            KS_EPOLLHUP));
        if (matched == 0U)
            continue;
        events[count].events = matched;
        events[count].data = ep->items[i].data;
        count++;
    }
    return count;
}

static int64_t fake_readlinkat(int dirfd, const char *path, char *buf,
                               uint64_t len)
{
    int file_index;
    const struct fake_file *file;
    uint64_t tlen;

    (void)dirfd;
    file_index = fake_find_file(path);
    if (file_index < 0)
        return -2; /* ENOENT */
    file = &g_files[file_index];
    if (!file->is_symlink)
        return -22; /* EINVAL */
    tlen = (uint64_t)strlen(file->symlink_target);
    if (tlen > len)
        tlen = len;
    memcpy(buf, file->symlink_target, (size_t)tlen);
    return (int64_t)tlen;
}

static int64_t fake_mknodat(int dirfd, const char *path, int mode,
                            uint64_t dev)
{
    (void)dirfd;
    (void)dev;
    if (fake_find_file(path) >= 0)
        return -17; /* EEXIST */
    if (fake_alloc_file(path, false, false, (uint32_t)mode) == NULL)
        return -28; /* ENOSPC */
    return 0;
}

static int64_t fake_chmodat(int dirfd, const char *path, int mode, int flags)
{
    int file_index;

    (void)dirfd;
    (void)flags;
    file_index = fake_find_file(path);
    if (file_index < 0)
        return -2;
    g_files[file_index].mode = (g_files[file_index].mode & KS_S_IFMT) |
                               ((uint32_t)mode & 07777U);
    g_files[file_index].ctime_sec = 4000;
    return 0;
}

static int64_t fake_fchmod(int fd, int mode)
{
    struct fake_file *file = fake_file_from_fd(fd);

    if (file == NULL)
        return -9;
    file->mode = (file->mode & KS_S_IFMT) |
                 ((uint32_t)mode & 07777U);
    file->ctime_sec = 4000;
    return 0;
}

static int64_t fake_chownat(int dirfd, const char *path, uint32_t uid,
                            uint32_t gid, int flags)
{
    int file_index;

    (void)dirfd;
    (void)flags;
    file_index = fake_find_file(path);
    if (file_index < 0)
        return -2;
    if (uid != 0xFFFFFFFFU)
        g_files[file_index].uid = uid;
    if (gid != 0xFFFFFFFFU)
        g_files[file_index].gid = gid;
    g_files[file_index].ctime_sec = 4000;
    return 0;
}

static int64_t fake_fchown(int fd, uint32_t uid, uint32_t gid)
{
    struct fake_file *file = fake_file_from_fd(fd);

    if (file == NULL)
        return -9;
    if (uid != 0xFFFFFFFFU)
        file->uid = uid;
    if (gid != 0xFFFFFFFFU)
        file->gid = gid;
    file->ctime_sec = 4000;
    return 0;
}

static int64_t fake_utimensat(int dirfd, const char *path,
                              const struct ks_host_timespec *times,
                              int flags)
{
    int file_index;

    (void)dirfd;
    (void)flags;
    file_index = fake_find_file(path);
    if (file_index < 0)
        return -2;
    if (times != NULL) {
        g_files[file_index].atime_sec = times[0].tv_sec;
        g_files[file_index].atime_nsec = (uint64_t)times[0].tv_nsec;
        g_files[file_index].mtime_sec = times[1].tv_sec;
        g_files[file_index].mtime_nsec = (uint64_t)times[1].tv_nsec;
    } else {
        g_files[file_index].atime_sec = 5000;
        g_files[file_index].mtime_sec = 6000;
    }
    g_files[file_index].ctime_sec = g_files[file_index].mtime_sec;
    g_files[file_index].ctime_nsec = g_files[file_index].mtime_nsec;
    return 0;
}

static int64_t fake_statfs(const char *path, struct ks_host_statfs *out)
{
    (void)path;
    memset(out, 0, sizeof(*out));
    out->f_type = 0xEF53;
    out->f_bsize = 4096;
    out->f_blocks = 262144;
    out->f_bfree = 131072;
    out->f_bavail = 131072;
    out->f_files = 65536;
    out->f_ffree = 32768;
    out->f_namelen = 255;
    out->f_frsize = 4096;
    return 0;
}

static int64_t fake_fstatfs(int fd, struct ks_host_statfs *out)
{
    if (fd < 0 || fd >= FAKE_FD_COUNT || g_fds[fd].kind == FAKE_FD_FREE)
        return -9;
    return fake_statfs("/", out);
}

static int64_t fake_linkat(int olddirfd, const char *oldpath, int newdirfd,
                           const char *newpath, int flags)
{
    int old_index;
    struct fake_file *old;
    struct fake_file *file;

    (void)olddirfd;
    (void)newdirfd;
    (void)flags;
    old_index = fake_find_file(oldpath);
    if (old_index < 0)
        return -2;
    if (fake_find_file(newpath) >= 0)
        return -17;
    old = &g_files[old_index];
    if (old->is_dir)
        return -1;
    file = fake_alloc_file(newpath, false, old->is_symlink, old->mode);
    if (file == NULL)
        return -28;
    file->ino = old->ino;
    file->uid = old->uid;
    file->gid = old->gid;
    file->nlink = old->nlink + 1U;
    old->nlink++;
    memcpy(file->data, old->data, sizeof(file->data));
    file->size = old->size;
    memcpy(file->symlink_target, old->symlink_target,
           sizeof(file->symlink_target));
    return 0;
}

static int64_t fake_symlinkat(const char *target, int newdirfd,
                              const char *linkpath)
{
    struct fake_file *file;

    (void)newdirfd;
    if (fake_find_file(linkpath) >= 0)
        return -17;
    file = fake_alloc_file(linkpath, false, true, 0777U);
    if (file == NULL)
        return -28;
    fake_copy_name(file->symlink_target, target);
    file->size = (uint64_t)strlen(file->symlink_target);
    return 0;
}

static const struct ks_host_file_ops g_file_ops = {
    .openat = fake_openat,
    .close = fake_close,
    .getcwd = fake_getcwd,
    .mkdirat = fake_mkdirat,
    .read = fake_read,
    .write = fake_write,
    .lseek = fake_lseek,
    .fstat = fake_fstat,
    .ftruncate = fake_ftruncate,
    .fsync = fake_fsync,
    .fdatasync = fake_fsync,
    .newfstatat = fake_newfstatat,
    .fcntl = fake_fcntl,
    .getdents64 = fake_getdents64,
    .ioctl = fake_ioctl,
    .eventfd2 = fake_eventfd2,
    .epoll_create1 = fake_epoll_create1,
    .epoll_ctl = fake_epoll_ctl,
    .epoll_pwait = fake_epoll_pwait,
    .pipe2 = fake_pipe2,
    .poll = fake_poll,
    .readlinkat = fake_readlinkat,
    .mknodat = fake_mknodat,
    .chmodat = fake_chmodat,
    .fchmod = fake_fchmod,
    .chownat = fake_chownat,
    .fchown = fake_fchown,
    .utimensat = fake_utimensat,
    .statfs = fake_statfs,
    .fstatfs = fake_fstatfs,
    .linkat = fake_linkat,
    .symlinkat = fake_symlinkat,
    .mount = fake_mount,
    .umount2 = fake_umount2,
};

/* ── syscall driver helpers ──────────────────────────────────────── */

static uint64_t invoke_syscall(uint64_t nr, uint64_t a0, uint64_t a1, uint64_t a2,
                               uint64_t a3, uint64_t a4, uint64_t a5)
{
    trap_frame_t frame;

    memset(&frame, 0, sizeof(frame));
    frame.rax = nr;
    frame.rdi = a0;
    frame.rsi = a1;
    frame.rdx = a2;
    frame.r10 = a3;
    frame.r8 = a4;
    frame.r9 = a5;
    frame.cs = 0x2BU;
    frame.ss = 0x23U;
    frame.rflags = 0x202U;

    ks_handler(&frame);
    return frame.rax;
}

static bool bytes_equal(const void *a, const char *b, size_t n)
{
    const uint8_t *p = (const uint8_t *)a;
    size_t i;

    for (i = 0; i < n; i++) {
        if (p[i] != (uint8_t)b[i])
            return false;
    }
    return true;
}

static uint64_t bad_user_addr(void)
{
    return (uint64_t)((uintptr_t)g_umem + (uintptr_t)FAKE_UMEM_SIZE + 16U);
}

/* ── smoke tests ─────────────────────────────────────────────────── */

static void test_identity(void)
{
    CHECK((uint32_t)invoke_syscall(39, 0, 0, 0, 0, 0, 0) == FAKE_PID); /* getpid */
    CHECK((uint32_t)invoke_syscall(186, 0, 0, 0, 0, 0, 0) == FAKE_TID); /* gettid */
    CHECK((uint32_t)invoke_syscall(110, 0, 0, 0, 0, 0, 0) == FAKE_PPID); /* getppid */
    CHECK((uint32_t)invoke_syscall(102, 0, 0, 0, 0, 0, 0) == FAKE_UID); /* getuid */
    CHECK((uint32_t)invoke_syscall(107, 0, 0, 0, 0, 0, 0) == FAKE_EUID); /* geteuid */
    CHECK((uint32_t)invoke_syscall(104, 0, 0, 0, 0, 0, 0) == FAKE_GID); /* getgid */
    CHECK((uint32_t)invoke_syscall(108, 0, 0, 0, 0, 0, 0) == FAKE_EGID); /* getegid */
}

static void test_scheduler(void)
{
    uint64_t before = g_yield_count;

    CHECK((int64_t)invoke_syscall(24, 0, 0, 0, 0, 0, 0) == 0); /* sched_yield */
    CHECK(g_yield_count == before + 1U);
}

static void test_console_write(void)
{
    const uint64_t data = (uint64_t)(uintptr_t)(g_umem + 0x100U);
    const uint64_t bad = bad_user_addr();

    memcpy(g_umem + 0x100U, "hello", 5U);
    g_console_len = 0U;

    CHECK((int64_t)invoke_syscall(1, 1, data, 5U, 0, 0, 0) == 5); /* write stdout */
    CHECK(g_console_len == 5U);
    CHECK(bytes_equal(g_console, "hello", 5U));

    memcpy(g_umem + 0x140U, "err", 3U);
    CHECK((int64_t)invoke_syscall(1, 2, (uint64_t)(uintptr_t)(g_umem + 0x140U), 3U,
                                  0, 0, 0) == 3); /* write stderr */
    CHECK(g_console_len == 8U);
    CHECK(bytes_equal(g_console + 5U, "err", 3U));

    CHECK((int64_t)invoke_syscall(1, 3, data, 1U, 0, 0, 0) == -EBADF);
    CHECK((int64_t)invoke_syscall(1, 1, bad, 4U, 0, 0, 0) == -EFAULT);
    CHECK((int64_t)invoke_syscall(1, 1, 0, 0U, 0, 0, 0) == 0);
}

static void test_time_and_info(void)
{
    struct kernel_timespec *ts = (struct kernel_timespec *)(void *)(g_umem + 0x200U);
    struct kernel_sysinfo *si = (struct kernel_sysinfo *)(void *)(g_umem + 0x300U);
    uint32_t *cpu = (uint32_t *)(void *)(g_umem + 0x380U);
    uint32_t *node = (uint32_t *)(void *)(g_umem + 0x384U);
    const uint64_t bad = bad_user_addr();

    memset(ts, 0, sizeof(*ts));
    CHECK((int64_t)invoke_syscall(228, 1, (uint64_t)(uintptr_t)ts, 0,
                                  0, 0, 0) == 0); /* clock_gettime MONOTONIC */
    CHECK(ts->tv_sec == 5);
    CHECK(ts->tv_nsec == 0);
    CHECK((int64_t)invoke_syscall(228, 1, bad, 0, 0, 0, 0) == -EFAULT);

    memset(si, 0, sizeof(*si));
    CHECK((int64_t)invoke_syscall(99, (uint64_t)(uintptr_t)si, 0,
                                  0, 0, 0, 0) == 0); /* sysinfo */
    CHECK(si->uptime == 12);
    CHECK(si->totalram == 1024U);
    CHECK(si->freeram == 512U);
    CHECK(si->mem_unit == 4096U);
    CHECK(si->procs == FAKE_PROCESSES);
    CHECK((int64_t)invoke_syscall(99, bad, 0, 0, 0, 0, 0) == -EFAULT);

    *cpu = 99U;
    *node = 99U;
    CHECK((int64_t)invoke_syscall(309, (uint64_t)(uintptr_t)cpu,
                                  (uint64_t)(uintptr_t)node, 0,
                                  0, 0, 0) == 0); /* getcpu */
    CHECK(*cpu == 0U);
    CHECK(*node == 0U);
}

static void test_rusage(void)
{
    uint64_t *ru = (uint64_t *)(void *)(g_umem + 0x400U);
    const uint64_t bad = bad_user_addr();

    memset(ru, 0, 18U * sizeof(uint64_t));
    CHECK((int64_t)invoke_syscall(98, 0, (uint64_t)(uintptr_t)ru,
                                  0, 0, 0, 0) == 0); /* getrusage SELF */
    CHECK(ru[0] == 1ULL);
    CHECK(ru[1] == 500000ULL);
    CHECK(ru[2] == 0ULL);
    CHECK(ru[3] == 250000ULL);
    CHECK((int64_t)invoke_syscall(98, 2, (uint64_t)(uintptr_t)ru,
                                  0, 0, 0, 0) == -EINVAL);
    CHECK((int64_t)invoke_syscall(98, 0, bad, 0, 0, 0, 0) == -EFAULT);
}

static void test_uname(void)
{
    struct kernel_utsname *u = (struct kernel_utsname *)(void *)(g_umem + 0x500U);
    const uint64_t bad = bad_user_addr();

    memset(u, 0, sizeof(*u));
    CHECK((int64_t)invoke_syscall(63, (uint64_t)(uintptr_t)u, 0,
                                  0, 0, 0, 0) == 0); /* uname */
    CHECK(bytes_equal(u->sysname, "Linux", 5U));
    CHECK(u->sysname[5] == '\0');
    CHECK(bytes_equal(u->nodename, "avatar", 6U));
    CHECK((int64_t)invoke_syscall(63, bad, 0, 0, 0, 0, 0) == -EFAULT);
}

static void test_tls(void)
{
    uint64_t *out = (uint64_t *)(void *)(g_umem + 0x600U);
    const uint64_t bad = bad_user_addr();

    g_fs_base = 0x11110000ULL;
    CHECK((int64_t)invoke_syscall(158, 0x1002U, 0x12345000ULL,
                                  0, 0, 0, 0) == 0); /* ARCH_SET_FS */
    CHECK(g_fs_base == 0x12345000ULL);

    *out = 0U;
    CHECK((int64_t)invoke_syscall(158, 0x1003U, (uint64_t)(uintptr_t)out,
                                  0, 0, 0, 0) == 0); /* ARCH_GET_FS */
    CHECK(*out == 0x12345000ULL);

    CHECK((int64_t)invoke_syscall(158, 0x9999U, 0, 0, 0, 0, 0) == -EINVAL);
    CHECK((int64_t)invoke_syscall(158, 0x1003U, bad, 0, 0, 0, 0) == -EFAULT);
}

static void test_errors_and_ports(void)
{
    uint64_t latency_before;
    uint64_t log_before;

    latency_before = g_latency_calls;
    CHECK((uint32_t)invoke_syscall(39, 0, 0, 0, 0, 0, 0) == FAKE_PID);
    CHECK(g_latency_calls > latency_before);

    CHECK((int64_t)invoke_syscall(202, 0, 99, 0, 0, 0, 0) == -ENOSYS); /* unsupported futex op */

    log_before = g_log_calls;
    CHECK((int64_t)invoke_syscall(9999, 0, 0, 0, 0, 0, 0) == -ENOSYS);
    CHECK(g_log_calls > log_before);

    {
        char trace_buf[512];
        int n = syscall_trace_render(0U, 4U, trace_buf, (int)sizeof(trace_buf));
        CHECK(n > 0);
    }
}


static void test_filesystem(void)
{
    const char *path = (const char *)(g_umem + 0x700U);
    const char *missing = (const char *)(g_umem + 0x720U);
    char *data = (char *)(g_umem + 0x740U);
    char *rbuf = (char *)(g_umem + 0x760U);
    struct kernel_stat *st = (struct kernel_stat *)(void *)(g_umem + 0x780U);
    struct kernel_stat *st2 = (struct kernel_stat *)(void *)(g_umem + 0x820U);
    int flags = KS_O_CREAT | KS_O_RDWR | KS_O_TRUNC;
    const uint64_t bad = bad_user_addr();
    int64_t fd;

    memcpy((char *)path, "/tmp/test", 10U);
    memcpy((char *)missing, "/does/not/exist", 16U);
    memcpy(data, "abc", 3U);

    fd = (int64_t)invoke_syscall(257, (uint64_t)(int64_t)KS_AT_FDCWD,
                                 (uint64_t)(uintptr_t)path, (uint64_t)flags,
                                 0644U, 0, 0);
    CHECK(fd >= 3);

    CHECK((int64_t)invoke_syscall(1, (uint64_t)fd, (uint64_t)(uintptr_t)data,
                                  3U, 0, 0, 0) == 3);
    CHECK((int64_t)invoke_syscall(8, (uint64_t)fd, 0U,
                                  KS_SEEK_SET, 0, 0, 0) == 0);
    memset(rbuf, 0, 8U);
    CHECK((int64_t)invoke_syscall(0, (uint64_t)fd, (uint64_t)(uintptr_t)rbuf,
                                  8U, 0, 0, 0) == 3);
    CHECK(bytes_equal(rbuf, "abc", 3U));

    memset(st, 0, sizeof(*st));
    CHECK((int64_t)invoke_syscall(5, (uint64_t)fd, (uint64_t)(uintptr_t)st,
                                  0, 0, 0, 0) == 0);
    CHECK(st->st_size == 3);
    CHECK((st->st_mode & KS_S_IFMT) == KS_S_IFREG);

    memset(st2, 0, sizeof(*st2));
    CHECK((int64_t)invoke_syscall(262,
                                  (uint64_t)(int64_t)KS_AT_FDCWD,
                                  (uint64_t)(uintptr_t)path,
                                  (uint64_t)(uintptr_t)st2, 0, 0, 0) == 0);
    CHECK(st2->st_size == 3);
    CHECK((st2->st_mode & KS_S_IFMT) == KS_S_IFREG);

    memset(st, 0, sizeof(*st));
    CHECK((int64_t)invoke_syscall(5, 1U, (uint64_t)(uintptr_t)st,
                                  0, 0, 0, 0) == 0);
    CHECK((st->st_mode & KS_S_IFMT) == KS_S_IFCHR);

    CHECK((int64_t)invoke_syscall(257, (uint64_t)(int64_t)KS_AT_FDCWD,
                                  bad, (uint64_t)flags, 0644U, 0, 0) == -EFAULT);
    CHECK((int64_t)invoke_syscall(257, (uint64_t)(int64_t)KS_AT_FDCWD,
                                  (uint64_t)(uintptr_t)missing,
                                  (uint64_t)KS_O_RDWR,
                                  0644U, 0, 0) == -ENOENT);

    CHECK((int64_t)invoke_syscall(3, (uint64_t)fd, 0, 0, 0, 0, 0) == 0);
    CHECK((int64_t)invoke_syscall(3, (uint64_t)fd, 0, 0, 0, 0, 0) == -EBADF);
    CHECK((int64_t)invoke_syscall(5, (uint64_t)fd, (uint64_t)(uintptr_t)st,
                                  0, 0, 0, 0) == -EBADF);
}


static bool fake_buffer_has_dirent(const void *buf, int64_t len,
                                   const char *name)
{
    int64_t off = 0;

    while (off + (int64_t)KS_DIRENT64_HEADER_SIZE <= len) {
        const struct ks_host_dirent64 *de =
            (const struct ks_host_dirent64 *)((const uint8_t *)buf + off);

        if (de->d_reclen == 0U ||
            off + (int64_t)de->d_reclen > len)
            return false;
        if (fake_streq(de->d_name, name))
            return true;
        off += (int64_t)de->d_reclen;
    }
    return false;
}

static void test_file_io_checks(void)
{
    const char *path = (const char *)(g_umem + 0xE00U);
    const char *sf_in = (const char *)(g_umem + 0xE20U);
    const char *sf_out = (const char *)(g_umem + 0xE40U);
    char *wbuf = (char *)(g_umem + 0xE60U);
    char *rbuf = (char *)(g_umem + 0xE80U);
    struct kernel_iovec *iov =
        (struct kernel_iovec *)(void *)(g_umem + 0xEC0U);
    int *pipefds = (int *)(void *)(g_umem + 0xEE0U);
    const uint64_t cwd = (uint64_t)(int64_t)KS_AT_FDCWD;
    const uint64_t bad = bad_user_addr();
    int64_t fd;
    int64_t fd_ro;
    int64_t fd_wo;
    int64_t sf_in_fd;
    int64_t sf_out_fd;
    uint64_t *off_ptr = (uint64_t *)(void *)(g_umem + 0xF00U);

    memcpy((char *)path, "/tmp/io", 8U);
    memcpy((char *)sf_in, "/tmp/sf_in", 11U);
    memcpy((char *)sf_out, "/tmp/sf_out", 12U);
    memcpy(wbuf, "abcdef", 6U);

    fd = (int64_t)invoke_syscall(257, cwd, (uint64_t)(uintptr_t)path,
                                 KS_O_CREAT | KS_O_RDWR | KS_O_TRUNC,
                                 0644U, 0, 0);
    CHECK(fd >= 3);
    CHECK((int64_t)invoke_syscall(1, (uint64_t)fd,
                                  (uint64_t)(uintptr_t)wbuf, 6U,
                                  0, 0, 0) == 6);
    memset(rbuf, 0, 8U);
    CHECK((int64_t)invoke_syscall(17, (uint64_t)fd,
                                  (uint64_t)(uintptr_t)rbuf, 3U,
                                  1, 0, 0) == 3);
    CHECK(bytes_equal(rbuf, "bcd", 3U));
    CHECK((int64_t)invoke_syscall(8, (uint64_t)fd, 0U,
                                  KS_SEEK_CUR, 0, 0, 0) == 6);

    memcpy(wbuf, "XYZ", 3U);
    CHECK((int64_t)invoke_syscall(18, (uint64_t)fd,
                                  (uint64_t)(uintptr_t)wbuf, 3U,
                                  2, 0, 0) == 3);
    CHECK((int64_t)invoke_syscall(8, (uint64_t)fd, 0U,
                                  KS_SEEK_CUR, 0, 0, 0) == 6);
    CHECK((int64_t)invoke_syscall(8, (uint64_t)fd, 0U,
                                  KS_SEEK_SET, 0, 0, 0) == 0);
    CHECK((int64_t)invoke_syscall(0, (uint64_t)fd,
                                  (uint64_t)(uintptr_t)rbuf, 6U,
                                  0, 0, 0) == 6);
    CHECK(bytes_equal(rbuf, "abXYZf", 6U));

    fd_wo = (int64_t)invoke_syscall(257, cwd, (uint64_t)(uintptr_t)path,
                                    KS_O_WRONLY, 0, 0, 0);
    fd_ro = (int64_t)invoke_syscall(257, cwd, (uint64_t)(uintptr_t)path,
                                    KS_O_RDONLY, 0, 0, 0);
    CHECK(fd_wo >= 3 && fd_ro >= 3);
    CHECK((int64_t)invoke_syscall(17, (uint64_t)fd_wo,
                                  (uint64_t)(uintptr_t)rbuf, 1U,
                                  0, 0, 0) == -EBADF);
    CHECK((int64_t)invoke_syscall(17, (uint64_t)fd_ro,
                                  (uint64_t)(uintptr_t)rbuf, 1U,
                                  0, 0, 0) == 1);
    CHECK((int64_t)invoke_syscall(18, (uint64_t)fd_ro,
                                  (uint64_t)(uintptr_t)wbuf, 1U,
                                  0, 0, 0) == -EBADF);
    CHECK((int64_t)invoke_syscall(3, (uint64_t)fd_wo, 0, 0, 0, 0, 0) == 0);
    CHECK((int64_t)invoke_syscall(3, (uint64_t)fd_ro, 0, 0, 0, 0, 0) == 0);

    CHECK((int64_t)invoke_syscall(293, (uint64_t)(uintptr_t)pipefds, 0,
                                  0, 0, 0, 0) == 0);
    CHECK((int64_t)invoke_syscall(17, (uint64_t)pipefds[0],
                                  (uint64_t)(uintptr_t)rbuf, 1U,
                                  0, 0, 0) == -ESPIPE);
    CHECK((int64_t)invoke_syscall(18, (uint64_t)pipefds[1],
                                  (uint64_t)(uintptr_t)wbuf, 1U,
                                  0, 0, 0) == -ESPIPE);
    CHECK((int64_t)invoke_syscall(3, (uint64_t)pipefds[0], 0, 0, 0, 0, 0) == 0);
    CHECK((int64_t)invoke_syscall(3, (uint64_t)pipefds[1], 0, 0, 0, 0, 0) == 0);

    iov[0].iov_base = (uint64_t)(uintptr_t)rbuf;
    iov[0].iov_len = (1ULL << 31) + 1U;
    CHECK((int64_t)invoke_syscall(19, (uint64_t)fd,
                                  (uint64_t)(uintptr_t)iov, 1U,
                                  0, 0, 0) == -EINVAL);
    CHECK((int64_t)invoke_syscall(20, (uint64_t)fd,
                                  (uint64_t)(uintptr_t)iov, 1U,
                                  0, 0, 0) == -EINVAL);
    iov[0].iov_base = bad;
    iov[0].iov_len = 4U;
    CHECK((int64_t)invoke_syscall(19, (uint64_t)fd,
                                  (uint64_t)(uintptr_t)iov, 1U,
                                  0, 0, 0) == -EFAULT);
    CHECK((int64_t)invoke_syscall(20, (uint64_t)fd,
                                  (uint64_t)(uintptr_t)iov, 1U,
                                  0, 0, 0) == -EFAULT);

    memcpy(wbuf, "sendfile-data", 13U);
    sf_in_fd = (int64_t)invoke_syscall(257, cwd,
                                       (uint64_t)(uintptr_t)sf_in,
                                       KS_O_CREAT | KS_O_RDWR | KS_O_TRUNC,
                                       0644U, 0, 0);
    sf_out_fd = (int64_t)invoke_syscall(257, cwd,
                                        (uint64_t)(uintptr_t)sf_out,
                                        KS_O_CREAT | KS_O_RDWR | KS_O_TRUNC,
                                        0644U, 0, 0);
    CHECK(sf_in_fd >= 3 && sf_out_fd >= 3);
    CHECK((int64_t)invoke_syscall(1, (uint64_t)sf_in_fd,
                                  (uint64_t)(uintptr_t)wbuf, 13U,
                                  0, 0, 0) == 13);
    CHECK((int64_t)invoke_syscall(8, (uint64_t)sf_in_fd, 0U,
                                  KS_SEEK_SET, 0, 0, 0) == 0);
    *off_ptr = 0U;
    CHECK((int64_t)invoke_syscall(40, (uint64_t)sf_out_fd,
                                  (uint64_t)sf_in_fd,
                                  (uint64_t)(uintptr_t)off_ptr, 13U,
                                  0, 0) == 13);
    CHECK(*off_ptr == 13U);
    CHECK((int64_t)invoke_syscall(8, (uint64_t)sf_out_fd, 0U,
                                  KS_SEEK_SET, 0, 0, 0) == 0);
    memset(rbuf, 0, 16U);
    CHECK((int64_t)invoke_syscall(0, (uint64_t)sf_out_fd,
                                  (uint64_t)(uintptr_t)rbuf, 13U,
                                  0, 0, 0) == 13);
    CHECK(bytes_equal(rbuf, "sendfile-data", 13U));

    CHECK((int64_t)invoke_syscall(40, (uint64_t)sf_out_fd, 1U,
                                  0, 1U, 0, 0) == -EINVAL);
    CHECK((int64_t)invoke_syscall(3, (uint64_t)sf_in_fd, 0, 0, 0, 0, 0) == 0);
    CHECK((int64_t)invoke_syscall(3, (uint64_t)sf_out_fd, 0, 0, 0, 0, 0) == 0);
    CHECK((int64_t)invoke_syscall(3, (uint64_t)fd, 0, 0, 0, 0, 0) == 0);
}

static void test_file_ops_checks(void)
{
    const char *path = (const char *)(g_umem + 0xF20U);
    struct kernel_stat *st = (struct kernel_stat *)(void *)(g_umem + 0xF40U);
    int *pipefds = (int *)(void *)(g_umem + 0xFE0U);
    const uint64_t cwd = (uint64_t)(int64_t)KS_AT_FDCWD;
    int64_t fd;

    memcpy((char *)path, "/tmp/perm", 10U);
    g_task_policy.umask = 0077U;
    fd = (int64_t)invoke_syscall(257, cwd, (uint64_t)(uintptr_t)path,
                                 KS_O_CREAT | KS_O_RDWR | KS_O_TRUNC,
                                 0666U, 0, 0);
    CHECK(fd >= 3);
    memset(st, 0, sizeof(*st));
    CHECK((int64_t)invoke_syscall(5, (uint64_t)fd,
                                  (uint64_t)(uintptr_t)st, 0, 0, 0, 0) == 0);
    CHECK((st->st_mode & 07777U) == 0600U);
    g_task_policy.umask = 0022U;
    CHECK((int64_t)invoke_syscall(3, (uint64_t)fd, 0, 0, 0, 0, 0) == 0);

    CHECK((int64_t)invoke_syscall(292, 1U, 1U, 0U, 0, 0, 0) == -EINVAL);
    CHECK((int64_t)invoke_syscall(292, 1U, 2U, 0x100U, 0, 0, 0) == -EINVAL);

    CHECK((int64_t)invoke_syscall(293, (uint64_t)(uintptr_t)pipefds,
                                  KS_O_DIRECTORY, 0, 0, 0, 0) == -EINVAL);
    CHECK((int64_t)invoke_syscall(293, (uint64_t)(uintptr_t)pipefds,
                                  KS_O_DIRECT, 0, 0, 0, 0) == 0);
    CHECK(((((int64_t)invoke_syscall(72, (uint64_t)pipefds[0],
                                     KS_F_GETFL, 0U, 0, 0, 0)) &
             KS_O_DIRECT) != 0));
    CHECK((int64_t)invoke_syscall(3, (uint64_t)pipefds[0], 0, 0, 0, 0, 0) == 0);
    CHECK((int64_t)invoke_syscall(3, (uint64_t)pipefds[1], 0, 0, 0, 0, 0) == 0);
}

static void test_file_stat_checks(void)
{
    const char *dirpath = (const char *)(g_umem + 0xE00U);
    const char *empty = (const char *)(g_umem + 0xE20U);
    const char *statpath = (const char *)(g_umem + 0xE40U);
    char *wbuf = (char *)(g_umem + 0xE60U);
    struct kernel_stat *st = (struct kernel_stat *)(void *)(g_umem + 0xE80U);
    char *dbuf = (char *)(g_umem + 0xF20U);
    const uint64_t cwd = (uint64_t)(int64_t)KS_AT_FDCWD;
    int64_t dirfd;
    int64_t fd;
    int64_t fd_ro;

    memcpy((char *)dirpath, "/tmp", 5U);
    memset((char *)empty, 0, 1U);
    memcpy((char *)statpath, "/tmp/stat", 10U);
    dirfd = (int64_t)invoke_syscall(257, cwd, (uint64_t)(uintptr_t)dirpath,
                                    KS_O_RDONLY, 0, 0, 0);
    CHECK(dirfd >= 3);

    memset(st, 0, sizeof(*st));
    CHECK((int64_t)invoke_syscall(262, (uint64_t)dirfd,
                                  (uint64_t)(uintptr_t)empty,
                                  (uint64_t)(uintptr_t)st, 0,
                                  0, 0) == 0);
    CHECK((st->st_mode & KS_S_IFMT) == KS_S_IFDIR);
    CHECK((int64_t)invoke_syscall(262, (uint64_t)dirfd,
                                  (uint64_t)(uintptr_t)empty, 0,
                                  0, 0, 0) == -EFAULT);
    CHECK((int64_t)invoke_syscall(262, (uint64_t)dirfd, 0,
                                  (uint64_t)(uintptr_t)st, 0,
                                  0, 0) == -EFAULT);
    CHECK((int64_t)invoke_syscall(5, (uint64_t)(int64_t)-1, 0,
                                  0, 0, 0, 0) == -EFAULT);
    CHECK((int64_t)invoke_syscall(217, (uint64_t)dirfd,
                                  (uint64_t)(uintptr_t)dbuf, 16U,
                                  0, 0, 0) == -EINVAL);

    fd = (int64_t)invoke_syscall(257, cwd, (uint64_t)(uintptr_t)statpath,
                                 KS_O_CREAT | KS_O_RDWR | KS_O_TRUNC,
                                 0644U, 0, 0);
    CHECK(fd >= 3);
    memcpy(wbuf, "abcdef", 6U);
    CHECK((int64_t)invoke_syscall(1, (uint64_t)fd,
                                  (uint64_t)(uintptr_t)wbuf, 6U,
                                  0, 0, 0) == 6);
    CHECK((int64_t)invoke_syscall(77, (uint64_t)fd, 3U,
                                  0, 0, 0, 0) == 0);
    memset(st, 0, sizeof(*st));
    CHECK((int64_t)invoke_syscall(5, (uint64_t)fd,
                                  (uint64_t)(uintptr_t)st,
                                  0, 0, 0, 0) == 0);
    CHECK(st->st_size == 3);
    CHECK((int64_t)invoke_syscall(77, (uint64_t)fd,
                                  (uint64_t)(int64_t)-1, 0,
                                  0, 0, 0) == -EINVAL);
    fd_ro = (int64_t)invoke_syscall(257, cwd,
                                    (uint64_t)(uintptr_t)statpath,
                                    KS_O_RDONLY, 0, 0, 0);
    CHECK(fd_ro >= 3);
    CHECK((int64_t)invoke_syscall(77, (uint64_t)fd_ro, 2U,
                                  0, 0, 0, 0) == -EINVAL);
    CHECK((int64_t)invoke_syscall(77, (uint64_t)dirfd, 2U,
                                  0, 0, 0, 0) == -EINVAL);
    CHECK((int64_t)invoke_syscall(77, 99U, 2U,
                                  0, 0, 0, 0) == -EBADF);
    CHECK((int64_t)invoke_syscall(74, (uint64_t)fd,
                                  0, 0, 0, 0, 0) == 0);
    CHECK((int64_t)invoke_syscall(75, (uint64_t)fd,
                                  0, 0, 0, 0, 0) == 0);
    CHECK((int64_t)invoke_syscall(3, (uint64_t)fd_ro, 0, 0, 0, 0, 0) == 0);
    CHECK((int64_t)invoke_syscall(3, (uint64_t)fd, 0, 0, 0, 0, 0) == 0);
    CHECK((int64_t)invoke_syscall(3, (uint64_t)dirfd, 0, 0, 0, 0, 0) == 0);
}

static void test_dir_checks(void)
{
    char *cwtbuf = (char *)(g_umem + 0xE00U);
    const char *path = (const char *)(g_umem + 0xE40U);
    struct kernel_stat *st = (struct kernel_stat *)(void *)(g_umem + 0xE60U);
    const uint64_t cwd = (uint64_t)(int64_t)KS_AT_FDCWD;

    memcpy((char *)path, "/tmp/newdir", 12U);
    CHECK((int64_t)invoke_syscall(79, 0, 32U, 0, 0, 0, 0) == -EFAULT);
    CHECK((int64_t)invoke_syscall(79, (uint64_t)(uintptr_t)cwtbuf, 0U,
                                  0, 0, 0, 0) == -EINVAL);
    CHECK((int64_t)invoke_syscall(79, (uint64_t)(uintptr_t)cwtbuf, 32U,
                                  0, 0, 0, 0) == 2);
    CHECK(cwtbuf[0] == '/' && cwtbuf[1] == '\0');
    CHECK((int64_t)invoke_syscall(79, (uint64_t)(uintptr_t)cwtbuf, 1U,
                                  0, 0, 0, 0) == -ERANGE);

    g_task_policy.umask = 0077U;
    CHECK((int64_t)invoke_syscall(258, cwd, (uint64_t)(uintptr_t)path,
                                  0777U, 0, 0, 0) == 0);
    memset(st, 0, sizeof(*st));
    CHECK((int64_t)invoke_syscall(262, cwd, (uint64_t)(uintptr_t)path,
                                  (uint64_t)(uintptr_t)st, 0,
                                  0, 0) == 0);
    CHECK((st->st_mode & KS_S_IFMT) == KS_S_IFDIR);
    CHECK((st->st_mode & 07777U) == 0700U);
    g_task_policy.umask = 0022U;
}

static void test_path_checks(void)
{
    char *longpath = (char *)(g_umem + 0x100U);
    const uint64_t cwd = (uint64_t)(int64_t)KS_AT_FDCWD;

    memset(longpath, 'a', 511U);
    longpath[511] = '\0';
    CHECK((int64_t)invoke_syscall(257, cwd, (uint64_t)(uintptr_t)longpath,
                                  KS_O_RDONLY, 0, 0, 0) == -ENAMETOOLONG);
    longpath[510] = '\0';
    CHECK((int64_t)invoke_syscall(257, cwd, (uint64_t)(uintptr_t)longpath,
                                  KS_O_RDONLY, 0, 0, 0) == -ENOENT);
}

static void test_fd_limit(void)
{
    const char *path = (const char *)(g_umem + 0xE00U);
    int *pipefds = (int *)(void *)(g_umem + 0xE20U);
    const uint64_t cwd = (uint64_t)(int64_t)KS_AT_FDCWD;
    int64_t fd;

    memcpy((char *)path, "/hello", 7U);
    g_task_policy.rlimits[7].cur = 3U;
    CHECK((int64_t)invoke_syscall(257, cwd, (uint64_t)(uintptr_t)path,
                                  KS_O_RDONLY, 0, 0, 0) == -EMFILE);
    CHECK((int64_t)invoke_syscall(293, (uint64_t)(uintptr_t)pipefds, 0,
                                  0, 0, 0, 0) == -EMFILE);
    CHECK((int64_t)invoke_syscall(72, 1U, KS_F_DUPFD, 0U,
                                  0, 0, 0) == -EMFILE);
    CHECK((int64_t)invoke_syscall(292, 1U, 3U, 0U, 0, 0, 0) == -EBADF);
    g_task_policy.rlimits[7].cur = 1024U;
    fd = (int64_t)invoke_syscall(257, cwd, (uint64_t)(uintptr_t)path,
                                 KS_O_RDONLY, 0, 0, 0);
    CHECK(fd >= 3);
    CHECK((int64_t)invoke_syscall(3, (uint64_t)fd, 0, 0, 0, 0, 0) == 0);
}

static void test_file_metadata(void)
{
    const char *meta = (const char *)(g_umem + 0x900U);
    const char *hard = (const char *)(g_umem + 0x980U);
    const char *hard2 = (const char *)(g_umem + 0x9C0U);
    const char *sym = (const char *)(g_umem + 0xA00U);
    const char *node = (const char *)(g_umem + 0xA40U);
    const char *node2 = (const char *)(g_umem + 0xA80U);
    const char *target = (const char *)(g_umem + 0xAC0U);
    const char *sym2 = (const char *)(g_umem + 0xAE0U);
    char *readbuf = (char *)(g_umem + 0xB00U);
    struct kernel_stat *st = (struct kernel_stat *)(void *)(g_umem + 0xB80U);
    struct kernel_stat *st2 = (struct kernel_stat *)(void *)(g_umem + 0xC20U);
    struct kernel_statfs *sfs =
        (struct kernel_statfs *)(void *)(g_umem + 0xCC0U);
    struct kernel_timespec *times =
        (struct kernel_timespec *)(void *)(g_umem + 0xD40U);
    const uint64_t cwd = (uint64_t)(int64_t)KS_AT_FDCWD;
    const uint64_t bad = bad_user_addr();
    int64_t fd;

    memcpy((char *)meta, "/tmp/meta", 10U);
    memcpy((char *)hard, "/tmp/meta.hard", 15U);
    memcpy((char *)hard2, "/tmp/meta.hard2", 16U);
    memcpy((char *)sym, "/tmp/meta.sym", 14U);
    memcpy((char *)node, "/tmp/node", 10U);
    memcpy((char *)node2, "/tmp/node2", 11U);
    memcpy((char *)target, "target", 7U);
    memcpy((char *)sym2, "/tmp/meta.sym2", 15U);

    fd = (int64_t)invoke_syscall(257, cwd, (uint64_t)(uintptr_t)meta,
                                 KS_O_CREAT | KS_O_RDWR |
                                     KS_O_TRUNC,
                                 0644U, 0, 0);
    CHECK(fd >= 3);

    memset(st, 0, sizeof(*st));
    CHECK((int64_t)invoke_syscall(5, (uint64_t)fd,
                                  (uint64_t)(uintptr_t)st, 0, 0, 0, 0) == 0);
    CHECK((st->st_mode & KS_S_IFMT) == KS_S_IFREG);
    CHECK((st->st_mode & 07777U) == 0644U);

    CHECK((int64_t)invoke_syscall(91, (uint64_t)fd, 0600U,
                                  0, 0, 0, 0) == 0); /* fchmod */
    memset(st, 0, sizeof(*st));
    CHECK((int64_t)invoke_syscall(5, (uint64_t)fd,
                                  (uint64_t)(uintptr_t)st, 0, 0, 0, 0) == 0);
    CHECK((st->st_mode & 07777U) == 0600U);

    CHECK((int64_t)invoke_syscall(93, (uint64_t)fd, 123U, 456U,
                                  0, 0, 0) == 0); /* fchown */
    memset(st, 0, sizeof(*st));
    CHECK((int64_t)invoke_syscall(5, (uint64_t)fd,
                                  (uint64_t)(uintptr_t)st, 0, 0, 0, 0) == 0);
    CHECK(st->st_uid == 123U);
    CHECK(st->st_gid == 456U);

    CHECK((int64_t)invoke_syscall(268, cwd, (uint64_t)(uintptr_t)meta,
                                  0750U, 0, 0, 0) == 0); /* fchmodat */
    CHECK((int64_t)invoke_syscall(260, cwd, (uint64_t)(uintptr_t)meta,
                                  321U, 654U, 0, 0) == 0); /* fchownat */
    CHECK((int64_t)invoke_syscall(90, (uint64_t)(uintptr_t)meta,
                                  0700U, 0, 0, 0, 0) == 0); /* chmod */
    CHECK((int64_t)invoke_syscall(92, (uint64_t)(uintptr_t)meta,
                                  111U, 222U, 0, 0, 0) == 0); /* chown */
    memset(st, 0, sizeof(*st));
    CHECK((int64_t)invoke_syscall(262, cwd, (uint64_t)(uintptr_t)meta,
                                  (uint64_t)(uintptr_t)st, 0,
                                  0, 0) == 0); /* newfstatat */
    CHECK((st->st_mode & 07777U) == 0700U);
    CHECK(st->st_uid == 111U);
    CHECK(st->st_gid == 222U);

    times[0].tv_sec = 111;
    times[0].tv_nsec = 111;
    times[1].tv_sec = 222;
    times[1].tv_nsec = 222;
    CHECK((int64_t)invoke_syscall(280, cwd, (uint64_t)(uintptr_t)meta,
                                  (uint64_t)(uintptr_t)times,
                                  0, 0, 0) == 0); /* utimensat */
    memset(st, 0, sizeof(*st));
    CHECK((int64_t)invoke_syscall(5, (uint64_t)fd,
                                  (uint64_t)(uintptr_t)st, 0, 0, 0, 0) == 0);
    CHECK(st->st_atime_sec == 111);
    CHECK(st->st_atime_nsec == 111U);
    CHECK(st->st_mtime_sec == 222);
    CHECK(st->st_mtime_nsec == 222U);

    CHECK((int64_t)invoke_syscall(133, (uint64_t)(uintptr_t)node,
                                  KS_S_IFREG | 0640U, 0U,
                                  0, 0, 0) == 0); /* mknod */
    CHECK((int64_t)invoke_syscall(259, cwd, (uint64_t)(uintptr_t)node2,
                                  KS_S_IFREG | 0600U, 0U,
                                  0, 0) == 0); /* mknodat */
    memset(st2, 0, sizeof(*st2));
    CHECK((int64_t)invoke_syscall(262, cwd, (uint64_t)(uintptr_t)node,
                                  (uint64_t)(uintptr_t)st2, 0,
                                  0, 0) == 0);
    CHECK((st2->st_mode & KS_S_IFMT) == KS_S_IFREG);
    CHECK((st2->st_mode & 07777U) == 0640U);
    memset(st2, 0, sizeof(*st2));
    CHECK((int64_t)invoke_syscall(262, cwd, (uint64_t)(uintptr_t)node2,
                                  (uint64_t)(uintptr_t)st2, 0,
                                  0, 0) == 0);
    CHECK((st2->st_mode & 07777U) == 0600U);

    CHECK((int64_t)invoke_syscall(88, (uint64_t)(uintptr_t)target,
                                  (uint64_t)(uintptr_t)sym, 0, 0, 0,
                                  0) == 0); /* symlink */
    memset(st2, 0, sizeof(*st2));
    CHECK((int64_t)invoke_syscall(262, cwd, (uint64_t)(uintptr_t)sym,
                                  (uint64_t)(uintptr_t)st2,
                                  KS_AT_SYMLINK_NOFOLLOW,
                                  0, 0) == 0); /* lstat */
    CHECK((st2->st_mode & KS_S_IFMT) == KS_S_IFLNK);
    memset(readbuf, 0, 16U);
    CHECK((int64_t)invoke_syscall(89, (uint64_t)(uintptr_t)sym,
                                  (uint64_t)(uintptr_t)readbuf, 16U,
                                  0, 0, 0) == 6); /* readlink */
    CHECK(bytes_equal(readbuf, "target", 6U));
    memset(readbuf, 0, 16U);
    CHECK((int64_t)invoke_syscall(267, cwd, (uint64_t)(uintptr_t)sym,
                                  (uint64_t)(uintptr_t)readbuf, 16U,
                                  0, 0) == 6); /* readlinkat */
    CHECK(bytes_equal(readbuf, "target", 6U));
    CHECK((int64_t)invoke_syscall(89, (uint64_t)(uintptr_t)meta,
                                  (uint64_t)(uintptr_t)readbuf, 16U,
                                  0, 0, 0) == -EINVAL);

    CHECK((int64_t)invoke_syscall(86, (uint64_t)(uintptr_t)meta,
                                  (uint64_t)(uintptr_t)hard, 0, 0, 0,
                                  0) == 0); /* link */
    memset(st, 0, sizeof(*st));
    CHECK((int64_t)invoke_syscall(5, (uint64_t)fd,
                                  (uint64_t)(uintptr_t)st, 0, 0, 0, 0) == 0);
    CHECK(st->st_nlink == 2U);
    memset(st2, 0, sizeof(*st2));
    CHECK((int64_t)invoke_syscall(262, cwd, (uint64_t)(uintptr_t)hard,
                                  (uint64_t)(uintptr_t)st2, 0,
                                  0, 0) == 0);
    CHECK(st2->st_ino == st->st_ino);
    CHECK(st2->st_nlink == 2U);

    CHECK((int64_t)invoke_syscall(265, cwd, (uint64_t)(uintptr_t)meta,
                                  cwd, (uint64_t)(uintptr_t)hard2,
                                  0, 0) == 0); /* linkat */
    memset(st2, 0, sizeof(*st2));
    CHECK((int64_t)invoke_syscall(262, cwd, (uint64_t)(uintptr_t)hard2,
                                  (uint64_t)(uintptr_t)st2, 0,
                                  0, 0) == 0);
    CHECK(st2->st_ino == st->st_ino);
    CHECK(st2->st_nlink == 3U);

    CHECK((int64_t)invoke_syscall(266, (uint64_t)(uintptr_t)target,
                                  cwd, (uint64_t)(uintptr_t)sym2,
                                  0, 0, 0) == 0); /* symlinkat */
    memset(readbuf, 0, 16U);
    CHECK((int64_t)invoke_syscall(267, cwd, (uint64_t)(uintptr_t)sym2,
                                  (uint64_t)(uintptr_t)readbuf, 16U,
                                  0, 0) == 6);
    CHECK(bytes_equal(readbuf, "target", 6U));

    memset(sfs, 0, sizeof(*sfs));
    CHECK((int64_t)invoke_syscall(137, (uint64_t)(uintptr_t)meta,
                                  (uint64_t)(uintptr_t)sfs, 0,
                                  0, 0, 0) == 0); /* statfs */
    CHECK(sfs->f_type == 0xEF53);
    CHECK(sfs->f_bsize == 4096);
    memset(sfs, 0, sizeof(*sfs));
    CHECK((int64_t)invoke_syscall(138, (uint64_t)fd,
                                  (uint64_t)(uintptr_t)sfs, 0,
                                  0, 0, 0) == 0); /* fstatfs */
    CHECK(sfs->f_type == 0xEF53);
    CHECK((int64_t)invoke_syscall(137, bad,
                                  (uint64_t)(uintptr_t)sfs, 0,
                                  0, 0, 0) == -EFAULT);

    CHECK((int64_t)invoke_syscall(3, (uint64_t)fd, 0, 0, 0, 0, 0) == 0);
}

static void test_pipe_poll_iovec(void)
{
    int *pipefds = (int *)(void *)(g_umem + 0x300U);
    struct ks_host_pollfd *pfds =
        (struct ks_host_pollfd *)(void *)(g_umem + 0x320U);
    struct kernel_iovec *iov =
        (struct kernel_iovec *)(void *)(g_umem + 0x340U);
    char *buf_a = (char *)(g_umem + 0x380U);
    char *buf_b = (char *)(g_umem + 0x390U);
    char *data_a = (char *)(g_umem + 0x3a0U);
    char *data_b = (char *)(g_umem + 0x3b0U);
    char *readbuf = (char *)(g_umem + 0x3c0U);
    char *path = (char *)(g_umem + 0x3e0U);
    uint8_t *fdset = (uint8_t *)(g_umem + 0x500U);
    uint64_t *timeval = (uint64_t *)(g_umem + 0x580U);
    int fd;

    CHECK((int64_t)invoke_syscall(293, (uint64_t)(uintptr_t)pipefds, 0U,
                                  0, 0, 0, 0) == 0);
    CHECK(pipefds[0] >= 3 && pipefds[1] >= 3 && pipefds[0] != pipefds[1]);
    CHECK((int64_t)invoke_syscall(72, (uint64_t)pipefds[1],
                                  KS_F_GETFD, 0U, 0, 0, 0) == 0);
    CHECK((int64_t)invoke_syscall(72, (uint64_t)pipefds[1],
                                  KS_F_SETFD,
                                  KS_FD_CLOEXEC, 0, 0, 0) == 0);
    CHECK((int64_t)invoke_syscall(72, (uint64_t)pipefds[1],
                                  KS_F_GETFD, 0U, 0, 0, 0) ==
          KS_FD_CLOEXEC);
    CHECK((int64_t)invoke_syscall(72, (uint64_t)pipefds[1],
                                  KS_F_SETFD, 0U, 0, 0, 0) == 0);
    CHECK((int64_t)invoke_syscall(72, (uint64_t)pipefds[1],
                                  KS_F_GETFL, 0U, 0, 0, 0) >= 0);
    CHECK((((int64_t)invoke_syscall(72, (uint64_t)pipefds[1],
                                    KS_F_GETFL, 0U, 0, 0, 0)) &
           KS_O_ACCMODE) == KS_O_WRONLY);
    {
        int64_t dupfd;

        CHECK((int64_t)invoke_syscall(72, (uint64_t)pipefds[1],
                                      KS_F_SETFL,
                                      KS_O_NONBLOCK, 0, 0, 0) == 0);
        CHECK((((int64_t)invoke_syscall(72, (uint64_t)pipefds[1],
                                        KS_F_GETFL, 0U, 0, 0, 0)) &
               KS_O_NONBLOCK) != 0);
        CHECK((int64_t)invoke_syscall(72, (uint64_t)pipefds[1],
                                      KS_F_SETFL, 0U, 0, 0, 0) == 0);
        dupfd = (int64_t)invoke_syscall(72, (uint64_t)pipefds[1],
                                        KS_F_DUPFD_CLOEXEC, 5U,
                                        0, 0, 0);
        CHECK(dupfd >= 5);
        CHECK((int64_t)invoke_syscall(72, (uint64_t)dupfd,
                                      KS_F_GETFD, 0U, 0, 0, 0) ==
              KS_FD_CLOEXEC);
        CHECK((int64_t)invoke_syscall(3, (uint64_t)dupfd, 0, 0, 0, 0, 0) == 0);
    }

    memcpy(data_a, "pi", 2U);
    memcpy(data_b, "pe", 2U);
    iov[0].iov_base = (uint64_t)(uintptr_t)data_a;
    iov[0].iov_len = 2U;
    iov[1].iov_base = (uint64_t)(uintptr_t)data_b;
    iov[1].iov_len = 2U;
    CHECK((int64_t)invoke_syscall(20, (uint64_t)pipefds[1],
                                  (uint64_t)(uintptr_t)iov, 2U, 0, 0, 0) == 4);

    memset(fdset, 0, 128U);
    fdset[pipefds[0] >> 3] |= (uint8_t)(1U << (pipefds[0] & 7));
    timeval[0] = 0U;
    timeval[1] = 0U;
    CHECK((int64_t)invoke_syscall(23, (uint64_t)(pipefds[0] + 1),
                                  (uint64_t)(uintptr_t)fdset, 0U, 0U,
                                  (uint64_t)(uintptr_t)timeval, 0U) == 1);
    CHECK((fdset[pipefds[0] >> 3] &
           (uint8_t)(1U << (pipefds[0] & 7))) != 0U);

    pfds[0].fd = pipefds[0];
    pfds[0].events = KS_POLLIN;
    pfds[0].revents = 0U;
    CHECK((int64_t)invoke_syscall(7, (uint64_t)(uintptr_t)pfds, 1U, 0U,
                                  0, 0, 0) == 1);
    CHECK((pfds[0].revents & KS_POLLIN) != 0U);

    memset(buf_a, 0, 2U);
    memset(buf_b, 0, 2U);
    iov[0].iov_base = (uint64_t)(uintptr_t)buf_a;
    iov[0].iov_len = 2U;
    iov[1].iov_base = (uint64_t)(uintptr_t)buf_b;
    iov[1].iov_len = 2U;
    CHECK((int64_t)invoke_syscall(19, (uint64_t)pipefds[0],
                                  (uint64_t)(uintptr_t)iov, 2U, 0, 0, 0) == 4);
    CHECK(bytes_equal(buf_a, "pi", 2U));
    CHECK(bytes_equal(buf_b, "pe", 2U));

    timeval[1] = 1000U;
    CHECK((int64_t)invoke_syscall(23, (uint64_t)(pipefds[0] + 1),
                                  (uint64_t)(uintptr_t)fdset, 0U, 0U,
                                  (uint64_t)(uintptr_t)timeval, 0U) == 0);
    pfds[0].revents = 0U;
    CHECK((int64_t)invoke_syscall(7, (uint64_t)(uintptr_t)pfds, 1U, 0U,
                                  0, 0, 0) == 0);
    pfds[0].revents = 0U;
    CHECK((int64_t)invoke_syscall(7, (uint64_t)(uintptr_t)pfds, 1U, 1U,
                                  0, 0, 0) == 0);

    CHECK((int64_t)invoke_syscall(3, (uint64_t)pipefds[0], 0, 0, 0, 0, 0) == 0);
    CHECK((int64_t)invoke_syscall(3, (uint64_t)pipefds[1], 0, 0, 0, 0, 0) == 0);

    memcpy(path, "/tmp/iovec", 11U);
    fd = (int)invoke_syscall(257, (uint64_t)(int64_t)KS_AT_FDCWD,
                             (uint64_t)(uintptr_t)path,
                             (uint64_t)(KS_O_CREAT |
                                        KS_O_RDWR |
                                        KS_O_TRUNC),
                             0644U, 0, 0);
    CHECK(fd >= 3);
    memcpy(data_a, "abcdef", 6U);
    CHECK((int64_t)invoke_syscall(1, (uint64_t)fd,
                                  (uint64_t)(uintptr_t)data_a, 6U,
                                  0, 0, 0) == 6);
    memcpy(data_a, "XY", 2U);
    CHECK((int64_t)invoke_syscall(18, (uint64_t)fd,
                                  (uint64_t)(uintptr_t)data_a, 2U, 2U,
                                  0, 0) == 2);
    memset(readbuf, 0, 3U);
    CHECK((int64_t)invoke_syscall(17, (uint64_t)fd,
                                  (uint64_t)(uintptr_t)readbuf, 3U, 1U,
                                  0, 0) == 3);
    CHECK(bytes_equal(readbuf, "bXY", 3U));
    CHECK((int64_t)invoke_syscall(8, (uint64_t)fd, 0U,
                                  KS_SEEK_CUR, 0, 0, 0) == 6);
    CHECK((int64_t)invoke_syscall(3, (uint64_t)fd, 0, 0, 0, 0, 0) == 0);

    memcpy(path, "/tmp", 5U);
    fd = (int)invoke_syscall(257, (uint64_t)(int64_t)KS_AT_FDCWD,
                             (uint64_t)(uintptr_t)path,
                             (uint64_t)(KS_O_RDONLY |
                                        KS_O_DIRECTORY),
                             0U, 0, 0);
    CHECK(fd >= 3);
    {
        char *dentbuf = (char *)(g_umem + 0x400U);
        int64_t n;

        memset(dentbuf, 0, 256U);
        n = (int64_t)invoke_syscall(217, (uint64_t)fd,
                                    (uint64_t)(uintptr_t)dentbuf, 256U,
                                    0, 0, 0);
        CHECK(n > 0);
        CHECK(fake_buffer_has_dirent(dentbuf, n, "test"));
    }
    CHECK((int64_t)invoke_syscall(3, (uint64_t)fd, 0, 0, 0, 0, 0) == 0);
}

static void test_eventfd(void)
{
    uint64_t *value = (uint64_t *)(void *)(g_umem + 0x600U);
    uint64_t *readback = (uint64_t *)(void *)(g_umem + 0x608U);
    struct ks_host_pollfd *pfds =
        (struct ks_host_pollfd *)(void *)(g_umem + 0x620U);
    int fd;
    int64_t rc;

    fd = (int)invoke_syscall(290, 0U, 0U, 0, 0, 0, 0);
    CHECK(fd >= 3);
    *value = 5U;
    CHECK((int64_t)invoke_syscall(1, (uint64_t)fd,
                                  (uint64_t)(uintptr_t)value, 8U,
                                  0, 0, 0) == 8);
    pfds[0].fd = fd;
    pfds[0].events = KS_POLLIN;
    pfds[0].revents = 0U;
    CHECK((int64_t)invoke_syscall(7, (uint64_t)(uintptr_t)pfds, 1U, 0U,
                                  0, 0, 0) == 1);
    CHECK((pfds[0].revents & KS_POLLIN) != 0U);
    CHECK((int64_t)invoke_syscall(0, (uint64_t)fd,
                                  (uint64_t)(uintptr_t)readback, 8U,
                                  0, 0, 0) == 8);
    CHECK(*readback == 5U);
    CHECK((int64_t)invoke_syscall(3, (uint64_t)fd, 0, 0, 0, 0, 0) == 0);

    fd = (int)invoke_syscall(290, 3U, KS_EFD_SEMAPHORE,
                             0, 0, 0, 0);
    CHECK(fd >= 3);
    *readback = 0U;
    CHECK((int64_t)invoke_syscall(0, (uint64_t)fd,
                                  (uint64_t)(uintptr_t)readback, 8U,
                                  0, 0, 0) == 8);
    CHECK(*readback == 1U);
    *readback = 0U;
    CHECK((int64_t)invoke_syscall(0, (uint64_t)fd,
                                  (uint64_t)(uintptr_t)readback, 8U,
                                  0, 0, 0) == 8);
    CHECK(*readback == 1U);
    *readback = 0U;
    CHECK((int64_t)invoke_syscall(0, (uint64_t)fd,
                                  (uint64_t)(uintptr_t)readback, 8U,
                                  0, 0, 0) == 8);
    CHECK(*readback == 1U);
    CHECK((int64_t)invoke_syscall(3, (uint64_t)fd, 0, 0, 0, 0, 0) == 0);

    fd = (int)invoke_syscall(290, 0U, KS_EFD_NONBLOCK,
                             0, 0, 0, 0);
    CHECK(fd >= 3);
    rc = (int64_t)invoke_syscall(0, (uint64_t)fd,
                                 (uint64_t)(uintptr_t)readback, 8U,
                                 0, 0, 0);
    CHECK(rc == -11);
    CHECK((int64_t)invoke_syscall(3, (uint64_t)fd, 0, 0, 0, 0, 0) == 0);
}

struct fake_user_epoll_event {
    uint32_t events;
    uint64_t data;
} __attribute__((packed));

static void test_epoll(void)
{
    uint64_t *value = (uint64_t *)(void *)(g_umem + 0x700U);
    struct fake_user_epoll_event *ctl =
        (struct fake_user_epoll_event *)(void *)(g_umem + 0x710U);
    struct fake_user_epoll_event *events =
        (struct fake_user_epoll_event *)(void *)(g_umem + 0x720U);
    int efd;
    int epfd;
    int64_t rc;

    efd = (int)invoke_syscall(290, 0U, 0U, 0, 0, 0, 0);
    CHECK(efd >= 3);
    epfd = (int)invoke_syscall(291, 0U, 0, 0, 0, 0, 0);
    CHECK(epfd >= 3);

    ctl->events = KS_EPOLLIN;
    ctl->data = 123U;
    CHECK((int64_t)invoke_syscall(233, (uint64_t)epfd,
                                  KS_EPOLL_CTL_ADD,
                                  (uint64_t)efd, (uint64_t)(uintptr_t)ctl,
                                  0, 0) == 0);
    CHECK((int64_t)invoke_syscall(233, (uint64_t)epfd,
                                  KS_EPOLL_CTL_ADD,
                                  (uint64_t)efd, (uint64_t)(uintptr_t)ctl,
                                  0, 0) == -17);

    memset(events, 0, 24U);
    CHECK((int64_t)invoke_syscall(232, (uint64_t)epfd,
                                  (uint64_t)(uintptr_t)events, 2U, 0U,
                                  0, 0) == 0);

    *value = 5U;
    CHECK((int64_t)invoke_syscall(1, (uint64_t)efd,
                                  (uint64_t)(uintptr_t)value, 8U,
                                  0, 0, 0) == 8);
    memset(events, 0, 24U);
    rc = (int64_t)invoke_syscall(232, (uint64_t)epfd,
                                 (uint64_t)(uintptr_t)events, 2U, 0U,
                                 0, 0);
    CHECK(rc == 1);
    CHECK(events[0].events == KS_EPOLLIN);
    CHECK(events[0].data == 123U);

    ctl->events = KS_EPOLLOUT;
    ctl->data = 456U;
    CHECK((int64_t)invoke_syscall(233, (uint64_t)epfd,
                                  KS_EPOLL_CTL_MOD,
                                  (uint64_t)efd, (uint64_t)(uintptr_t)ctl,
                                  0, 0) == 0);
    memset(events, 0, 24U);
    rc = (int64_t)invoke_syscall(232, (uint64_t)epfd,
                                 (uint64_t)(uintptr_t)events, 2U, 0U,
                                 0, 0);
    CHECK(rc == 1);
    CHECK(events[0].events == KS_EPOLLOUT);
    CHECK(events[0].data == 456U);

    CHECK((int64_t)invoke_syscall(233, (uint64_t)epfd,
                                  KS_EPOLL_CTL_DEL,
                                  (uint64_t)efd, 0U, 0, 0) == 0);
    memset(events, 0, 24U);
    CHECK((int64_t)invoke_syscall(232, (uint64_t)epfd,
                                  (uint64_t)(uintptr_t)events, 2U, 0U,
                                  0, 0) == 0);

    CHECK((int64_t)invoke_syscall(3, (uint64_t)epfd, 0, 0, 0, 0, 0) == 0);
    CHECK((int64_t)invoke_syscall(3, (uint64_t)efd, 0, 0, 0, 0, 0) == 0);
}

static void test_io_signal_mask(void)
{
    uint64_t saved_blocked;
    const uint64_t mask = 1ULL << 16U; /* SIGCHLD */
    int efd;
    int epfd;

    efd = (int)invoke_syscall(290, 0U, 0U, 0, 0, 0, 0);
    CHECK(efd >= 3);
    epfd = (int)invoke_syscall(291, 0U, 0, 0, 0, 0, 0);
    CHECK(epfd >= 3);
    CHECK((int64_t)invoke_syscall(233, (uint64_t)epfd, 99U,
                                  (uint64_t)efd, 0U, 0, 0) == -EINVAL);
    CHECK((int64_t)invoke_syscall(290, 0U, 0x10000U,
                                  0, 0, 0, 0) == -EINVAL);
    CHECK((int64_t)invoke_syscall(291, 0x10000U, 0, 0, 0, 0, 0) == -EINVAL);
    CHECK((int64_t)invoke_syscall(3, (uint64_t)epfd, 0, 0, 0, 0, 0) == 0);
    CHECK((int64_t)invoke_syscall(3, (uint64_t)efd, 0, 0, 0, 0, 0) == 0);

    saved_blocked = g_signal.blocked;
    g_signal.blocked = mask;
    g_poll_saw_unblocked = false;
    g_poll_expect_unblocked = true;
    CHECK((int64_t)invoke_syscall(
              270, 0U, 0U, 0U, 0U, 0U,
              (uint64_t)(uintptr_t)(g_umem + 0x900U)) == -EINTR);
    CHECK(g_poll_saw_unblocked);
    CHECK(g_signal.blocked == mask);

    g_poll_saw_unblocked = false;
    g_poll_expect_unblocked = true;
    CHECK((int64_t)invoke_syscall(
              271, 0U, 0U, 0U,
              (uint64_t)(uintptr_t)(g_umem + 0x900U),
              0, 0) == -EINTR);
    CHECK(g_poll_saw_unblocked);
    CHECK(g_signal.blocked == mask);

    epfd = (int)invoke_syscall(291, 0U, 0, 0, 0, 0, 0);
    CHECK(epfd >= 3);
    g_poll_saw_unblocked = false;
    g_poll_expect_unblocked = true;
    CHECK((int64_t)invoke_syscall(
              281, (uint64_t)epfd,
              (uint64_t)(uintptr_t)(g_umem + 0x920U), 2U, 0U,
              (uint64_t)(uintptr_t)(g_umem + 0x900U), 8U) == -EINTR);
    CHECK(g_poll_saw_unblocked);
    CHECK(g_signal.blocked == mask);
    CHECK((int64_t)invoke_syscall(3, (uint64_t)epfd, 0, 0, 0, 0, 0) == 0);
    g_signal.blocked = saved_blocked;
}

static void test_futex(void)
{
    uint32_t *word = (uint32_t *)(void *)(g_umem + 0x300U);
    uint32_t *expect = (uint32_t *)(void *)(g_umem + 0x310U);

    *word = 7U;
    *expect = 8U;
    CHECK((int64_t)invoke_syscall(202, (uint64_t)(uintptr_t)word, 0U,
                                  *expect, 0U, 0, 0) == -11);
    CHECK(g_futex_wait_calls == 1);
    *expect = 7U;
    CHECK((int64_t)invoke_syscall(202, (uint64_t)(uintptr_t)word, 0U,
                                  *expect, 0U, 0, 0) == 0);
    CHECK((int64_t)invoke_syscall(202, (uint64_t)(uintptr_t)word, 1U,
                                  1U, 0U, 0, 0) == 1);
    CHECK(g_futex_wait_calls == 2);
    CHECK(g_futex_wake_calls == 1);
    CHECK(g_futex_last_uaddr == (uint64_t)(uintptr_t)word);
    CHECK((int64_t)invoke_syscall(202, (uint64_t)(uintptr_t)word, 1U,
                                  1U, 0U, 0, 0) == 0);
    CHECK((int64_t)invoke_syscall(202, (uint64_t)(uintptr_t)word, 6U,
                                  0U, 0U, 0, 0) == -95); /* ENOTSUP */
    CHECK((int64_t)invoke_syscall(202, (uint64_t)(uintptr_t)word, 0U,
                                  7U, (uint64_t)(uintptr_t)expect,
                                  0, 0) == 0);
    CHECK(g_futex_last_deadline != UINT64_MAX);
}

static void test_mount(void)
{
    static const char source[] = "/test.img";
    static const char target[] = "/mnt";
    static const char fstype[] = "ext4";
    char *usrc = (char *)(g_umem + 0xA00U);
    char *udst = (char *)(g_umem + 0xA40U);
    char *utype = (char *)(g_umem + 0xA80U);

    memcpy(usrc, source, sizeof(source));
    memcpy(udst, target, sizeof(target));
    memcpy(utype, fstype, sizeof(fstype));
    CHECK((int64_t)invoke_syscall(165, (uint64_t)(uintptr_t)usrc,
                                  (uint64_t)(uintptr_t)udst,
                                  (uint64_t)(uintptr_t)utype,
                                  KS_MS_RDONLY, 0, 0) == 0);
    CHECK(g_mount_calls == 1);
    CHECK(g_mount_flags == KS_MS_RDONLY);
    CHECK(bytes_equal(g_mount_source, source, sizeof(source)));
    CHECK(bytes_equal(g_mount_target, target, sizeof(target)));
    CHECK(bytes_equal(g_mount_fstype, fstype, sizeof(fstype)));
    CHECK((int64_t)invoke_syscall(166, (uint64_t)(uintptr_t)udst,
                                  0, 0, 0, 0, 0) == 0);
    CHECK(g_umount_calls == 1);
    CHECK(g_umount_flags == 0);
    CHECK(bytes_equal(g_umount_target, target, sizeof(target)));
}

static void test_ioctl(void)
{
    struct ks_host_termios *t =
        (struct ks_host_termios *)(void *)(g_umem + 0x680U);
    struct ks_host_winsize *ws =
        (struct ks_host_winsize *)(void *)(g_umem + 0x6b0U);
    int *on = (int *)(void *)(g_umem + 0x6c0U);
    int *pipefds = (int *)(void *)(g_umem + 0x6c8U);
    char *readbuf = (char *)(g_umem + 0x6d0U);
    int *pgrp_in = (int *)(void *)(g_umem + 0x6e0U);
    int *pgrp_out = (int *)(void *)(g_umem + 0x6e4U);

    memset(t, 0, sizeof(*t));
    CHECK((int64_t)invoke_syscall(16, 1U, KS_TCGETS,
                                  (uint64_t)(uintptr_t)t, 0, 0, 0) == 0);
    t->c_lflag = 0x12345678U;
    CHECK((int64_t)invoke_syscall(16, 1U, KS_TCSETS,
                                  (uint64_t)(uintptr_t)t, 0, 0, 0) == 0);
    memset(t, 0, sizeof(*t));
    CHECK((int64_t)invoke_syscall(16, 1U, KS_TCGETS,
                                  (uint64_t)(uintptr_t)t, 0, 0, 0) == 0);
    CHECK(t->c_lflag == 0x12345678U);

    memset(ws, 0, sizeof(*ws));
    CHECK((int64_t)invoke_syscall(16, 1U, KS_TIOCGWINSZ,
                                  (uint64_t)(uintptr_t)ws, 0, 0, 0) == 0);
    CHECK(ws->ws_row == 24U);
    CHECK(ws->ws_col == 80U);

    CHECK((int64_t)invoke_syscall(16, 1U, 0xdeadbeefU, 0U,
                                  0, 0, 0) == -25);

    *pgrp_in = 1234;
    *pgrp_out = 0;
    CHECK((int64_t)invoke_syscall(16, 1U, TIOCSPGRP,
                                  (uint64_t)(uintptr_t)pgrp_in,
                                  0, 0, 0) == 0);
    CHECK((int64_t)invoke_syscall(16, 1U, TIOCGPGRP,
                                  (uint64_t)(uintptr_t)pgrp_out,
                                  0, 0, 0) == 0);
    CHECK(*pgrp_out == 1234);
    CHECK((int64_t)invoke_syscall(16, 1U, TIOCGPGRP, 0U,
                                  0, 0, 0) == -EFAULT);
    CHECK((int64_t)invoke_syscall(16, 1U, TIOCSPGRP, 0U,
                                  0, 0, 0) == -EFAULT);
    CHECK((int64_t)invoke_syscall(16, 1U, TIOCSCTTY, 0U,
                                  0, 0, 0) == 0);
    CHECK((int64_t)invoke_syscall(16, 1U, TIOCNOTTY, 0U,
                                  0, 0, 0) == 0);

    CHECK((int64_t)invoke_syscall(293, (uint64_t)(uintptr_t)pipefds, 0U,
                                  0, 0, 0, 0) == 0);
    CHECK((int64_t)invoke_syscall(16, (uint64_t)pipefds[0],
                                  KS_TCGETS,
                                  (uint64_t)(uintptr_t)t, 0, 0, 0) == -25);
    *on = 1;
    CHECK((int64_t)invoke_syscall(16, (uint64_t)pipefds[0], FIONBIO,
                                  (uint64_t)(uintptr_t)on, 0, 0, 0) == 0);
    CHECK((((int64_t)invoke_syscall(72, (uint64_t)pipefds[0],
                                    KS_F_GETFL, 0U, 0, 0, 0)) &
           KS_O_NONBLOCK) != 0);
    CHECK((int64_t)invoke_syscall(0, (uint64_t)pipefds[0],
                                  (uint64_t)(uintptr_t)readbuf, 1U,
                                  0, 0, 0) == -11);
    CHECK((int64_t)invoke_syscall(3, (uint64_t)pipefds[0], 0, 0, 0, 0, 0) == 0);
    CHECK((int64_t)invoke_syscall(3, (uint64_t)pipefds[1], 0, 0, 0, 0, 0) == 0);
}

static void test_sleep(void)
{
    struct kernel_timespec *req =
        (struct kernel_timespec *)(void *)(g_umem + 0x780U);
    struct kernel_timespec *rem =
        (struct kernel_timespec *)(void *)(g_umem + 0x790U);
    uint64_t before = g_sleep_calls;

    req->tv_sec = 0;
    req->tv_nsec = 2000000;
    rem->tv_sec = -1;
    rem->tv_nsec = -1;
    CHECK((int64_t)invoke_syscall(35, (uint64_t)(uintptr_t)req,
                                  (uint64_t)(uintptr_t)rem, 0, 0, 0, 0) == 0);
    CHECK(g_sleep_calls == before + 1U);
    CHECK(g_last_sleep_deadline == 5002000000ULL);
    /* Native leaves rem untouched on success. */
    CHECK(rem->tv_sec == -1 && rem->tv_nsec == -1);

    req->tv_sec = 0;
    req->tv_nsec = 1000000;
    rem->tv_sec = -1;
    rem->tv_nsec = -1;
    CHECK((int64_t)invoke_syscall(230, 1U, 0U,
                                  (uint64_t)(uintptr_t)req,
                                  (uint64_t)(uintptr_t)rem, 0, 0) == 0);
    CHECK(g_sleep_calls == before + 2U);
    CHECK(g_last_sleep_deadline == 5001000000ULL);
    CHECK(rem->tv_sec == -1 && rem->tv_nsec == -1);

    req->tv_sec = 5;
    req->tv_nsec = 3000000;
    CHECK((int64_t)invoke_syscall(230, 1U, 1U,
                                  (uint64_t)(uintptr_t)req, 0, 0, 0) == 0);
    CHECK(g_sleep_calls == before + 3U);
    CHECK(g_last_sleep_deadline == 5003000000ULL);

    /* Signal interruption: nanosleep writes the remaining time. */
    req->tv_sec = 1;
    req->tv_nsec = 500000000;
    rem->tv_sec = -1;
    rem->tv_nsec = -1;
    g_sleep_interrupt = 1;
    CHECK((int64_t)invoke_syscall(35, (uint64_t)(uintptr_t)req,
                                  (uint64_t)(uintptr_t)rem, 0, 0, 0, 0) == -EINTR);
    CHECK(rem->tv_sec == 1 && rem->tv_nsec == 500000000);

    /* clock_nanosleep also propagates EINTR and rem like the native core. */
    req->tv_sec = 0;
    req->tv_nsec = 250000000;
    rem->tv_sec = -1;
    rem->tv_nsec = -1;
    g_sleep_interrupt = 1;
    CHECK((int64_t)invoke_syscall(230, 1U, 0U,
                                  (uint64_t)(uintptr_t)req,
                                  (uint64_t)(uintptr_t)rem, 0, 0) == -EINTR);
    CHECK(rem->tv_sec == 0 && rem->tv_nsec == 250000000);

    CHECK((int64_t)invoke_syscall(230, 2U, 0U,
                                  (uint64_t)(uintptr_t)req,
                                  (uint64_t)(uintptr_t)rem, 0, 0) == -22);
    CHECK((int64_t)invoke_syscall(35, bad_user_addr(), 0, 0, 0, 0, 0) == -14);
}

static void request_exit(void)
{
    (void)invoke_syscall(60, 42, 0, 0, 0, 0, 0); /* exit(42) */
}

static void request_exit_group(void)
{
    (void)invoke_syscall(231, 7, 0, 0, 0, 0, 0); /* exit_group(7) */
}

struct fake_user_stack {
    uint64_t ss_sp;
    int32_t ss_flags;
    uint32_t pad;
    uint64_t ss_size;
};

static void test_sigaltstack(void)
{
    struct fake_user_stack *next =
        (struct fake_user_stack *)(void *)(g_umem + 0x7C0U);
    struct fake_user_stack *old =
        (struct fake_user_stack *)(void *)(g_umem + 0x7E0U);

    old->ss_sp = 0xA5A5A5A5A5A5A5A5ULL;
    old->ss_flags = -1;
    old->ss_size = 0xA5A5A5A5A5A5A5A5ULL;
    CHECK((int64_t)invoke_syscall(131, 0U,
                                  (uint64_t)(uintptr_t)old, 0, 0, 0, 0) == 0);
    CHECK(old->ss_sp == 0U && old->ss_flags == 2 && old->ss_size == 0U);

    next->ss_sp = 0x70000000ULL;
    next->ss_flags = 0;
    next->pad = 0U;
    next->ss_size = 0x10000ULL;
    CHECK((int64_t)invoke_syscall(131, (uint64_t)(uintptr_t)next,
                                  (uint64_t)(uintptr_t)old, 0, 0, 0, 0) == 0);
    CHECK(old->ss_flags == 2);
    CHECK((int64_t)invoke_syscall(131, 0U,
                                  (uint64_t)(uintptr_t)old, 0, 0, 0, 0) == 0);
    CHECK(old->ss_sp == 0x70000000ULL && old->ss_flags == 0 &&
          old->ss_size == 0x10000ULL);

    next->ss_flags = 1; /* SS_ONSTACK */
    CHECK((int64_t)invoke_syscall(131, (uint64_t)(uintptr_t)next, 0,
                                  0, 0, 0, 0) == -22);

    next->ss_flags = 2; /* SS_DISABLE */
    CHECK((int64_t)invoke_syscall(131, (uint64_t)(uintptr_t)next, 0,
                                  0, 0, 0, 0) == 0);
    CHECK((int64_t)invoke_syscall(131, 0U,
                                  (uint64_t)(uintptr_t)old, 0, 0, 0, 0) == 0);
    CHECK(old->ss_sp == 0U && old->ss_flags == 2 && old->ss_size == 0U);

    next->ss_flags = 0;
    next->ss_sp = 0U;
    next->ss_size = 0x10000ULL;
    CHECK((int64_t)invoke_syscall(131, (uint64_t)(uintptr_t)next, 0,
                                  0, 0, 0, 0) == -22);
    CHECK((int64_t)invoke_syscall(131, 0U, bad_user_addr(),
                                  0, 0, 0, 0) == -14);
}

static void test_exit(void)
{
    int status = -1;

    CHECK(fake_platform_capture_exit(request_exit, &status) == 1);
    CHECK(status == 42);

    status = -1;
    CHECK(fake_platform_capture_exit(request_exit_group, &status) == 1);
    CHECK(status == 7);
}

static int run_smoke(void)
{
    fake_platform_printf("fake host smoke: start\n");

    test_identity();
    test_scheduler();
    test_console_write();
    test_time_and_info();
    test_rusage();
    test_uname();
    test_tls();
    test_errors_and_ports();
    test_filesystem();
    test_file_io_checks();
    test_file_ops_checks();
    test_file_stat_checks();
    test_dir_checks();
    test_path_checks();
    test_fd_limit();
    test_file_metadata();
    test_pipe_poll_iovec();
    test_eventfd();
    test_epoll();
    test_io_signal_mask();
    test_futex();
    test_mount();
    test_ioctl();
    test_sleep();
    test_sigaltstack();
    test_exit();

    fake_platform_printf("fake host smoke: %s (%d checks, %d failures)\n",
                         g_failures == 0 ? "PASS" : "FAIL", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}

int fake_host_smoke(void)
{
    ks_set_memory_ops(&g_memory_ops);
    ks_set_system_ops(&g_system_ops);
    ks_set_task_ops(&g_task_ops);
    ks_set_log_ops(&g_log_ops);
    ks_set_file_ops(&g_file_ops);
    fake_fs_init();
    return run_smoke();
}
