/*
   SPDX-License-Identifier: MIT

   Host-backed file/fd syscall frontend (Stage 7).

   When KS_ENABLE_FS=1 and KS_ENABLE_NATIVE_FS=0, the
   avatar-next fs/io tree is not compiled. These handlers keep the original
   syscall switch and implement the file ABI through
   struct ks_host_file_ops. The host owns the per-process fd table,
   path resolution, console/file objects and filesystem backend.

   User pointers are handled here through the host memory port. Paths and
   data buffers passed to the host are kernel addresses.
*/
#include "linux/ks_config.h"

#include "ks_host.h"
#include "linux/syscall_internal.h"
#include "linux/ks_host_fs.h"
#include "ks_string.h"

#include "fs/kernel_stat.h"

static const struct ks_host_file_ops *g_file_ops;
/* Host ioctl may manage the foreground pgrp; keep the native fallback state. */
static uint32_t g_hostfs_fg_pgid;

void ks_set_file_ops(const struct ks_host_file_ops *ops)
{
    g_file_ops = ops;
}

#if KS_ENABLE_FS && !KS_ENABLE_NATIVE_FS

#define HOSTFS_PATH_MAX 512
#define HOSTFS_IO_CHUNK 1024
#define HOSTFS_IOV_MAX 1024
#define HOSTFS_POLL_MAX 128
#define HOSTFS_DENTS_CHUNK 4096
#define HOSTFS_SELECT_MAX_FDS 1024U
#define HOSTFS_SELECT_SET_BYTES 128U
#define HOSTFS_EPOLL_MAX_EVENTS 64
#define HOSTFS_READLINK_MAX 1024U

#if ARCH_X86_64
struct hostfs_epoll_event_abi {
    uint32_t events;
    uint64_t data;
} __attribute__((packed));
_Static_assert(sizeof(struct hostfs_epoll_event_abi) == 12U,
               "x86_64 epoll_event ABI must be packed");
#else
struct hostfs_epoll_event_abi {
    uint32_t events;
    uint64_t data;
};
_Static_assert(sizeof(struct hostfs_epoll_event_abi) == 16U,
               "epoll_event ABI layout mismatch");
#endif

_Static_assert(sizeof(struct ks_host_pollfd) == 8U,
               "Linux pollfd ABI must be 8 bytes");
_Static_assert(__builtin_offsetof(struct ks_host_dirent64, d_name) ==
                   KS_DIRENT64_HEADER_SIZE,
               "Linux dirent64 header ABI mismatch");

static void hostfs_enosys(uint64_t regs[6])
{
    regs[0] = (uint64_t)(int64_t)-ENOSYS;
}

static int hostfs_copy_path(const char *upath, char *kpath)
{
    if (upath == NULL)
        return -EFAULT;
    /*
       Copy byte-wise so a path that hits HOSTFS_PATH_MAX is reported as
       ENAMETOOLONG, not EFAULT like an unmapped user string. This mirrors
       native resolve_path_at()'s distinction between the two failures.
    */
    for (uint32_t i = 0U; i < HOSTFS_PATH_MAX - 1U; i++) {
        char c;

        if (copy_from_user_bytes(upath + i, &c, 1) < 0)
            return -EFAULT;
        kpath[i] = c;
        if (c == '\0')
            return 0;
    }
    kpath[HOSTFS_PATH_MAX - 1U] = '\0';
    return -ENAMETOOLONG;
}

#define HOSTFS_COPY_PATH_OR_RETURN(regs, upath, kpath)                  \
    do {                                                                \
        int hostfs_path_rc = hostfs_copy_path((upath), (kpath));        \
        if (hostfs_path_rc < 0) {                                       \
            (regs)[0] = (uint64_t)(int64_t)hostfs_path_rc;              \
            return;                                                     \
        }                                                               \
    } while (0)

static int hostfs_open_flags_from_user(int flags)
{
#if ARCH_AARCH64
    /* AArch64 uses different O_DIRECTORY/O_NOFOLLOW/O_DIRECT/O_LARGEFILE
       bit positions from asm-generic. The host port uses canonical
       asm-generic/x86_64 values. */
    int out = flags & ~(040000 | 0100000 | 0200000 | 0400000);
    if (flags & 040000)
        out |= KS_O_DIRECTORY;
    if (flags & 0100000)
        out |= KS_O_NOFOLLOW;
    if (flags & 0200000)
        out |= KS_O_DIRECT;
    if (flags & 0400000)
        out |= KS_O_LARGEFILE;
    return out;
#else
    return flags;
#endif
}

#define HOSTFS_RLIMIT_NOFILE 7U

static bool hostfs_fd_over_nofile(int64_t fd)
{
    struct ks_host_task_policy *policy;

    if (fd < 0)
        return false;
    policy = ks_task_policy();
    if (policy == NULL)
        return false;
    return (uint64_t)fd >= policy->rlimits[HOSTFS_RLIMIT_NOFILE].cur;
}

static int64_t hostfs_close_if_over_nofile(int64_t fd)
{
    if (!hostfs_fd_over_nofile(fd))
        return fd;
    if (g_file_ops != NULL && g_file_ops->close != NULL)
        (void)g_file_ops->close((int)fd);
    return -EMFILE;
}

static int hostfs_stat_to_user(const struct ks_host_stat *hs, void *ubuf)
{
    struct kernel_stat kst;

    memset(&kst, 0, sizeof(kst));
    kst.st_dev = hs->dev;
    kst.st_ino = hs->ino;
    kst.st_nlink = hs->nlink;
    kst.st_mode = hs->mode;
    kst.st_uid = hs->uid;
    kst.st_gid = hs->gid;
    kst.st_rdev = hs->rdev;
    kst.st_size = hs->size;
    kst.st_blksize = hs->blksize;
    kst.st_blocks = hs->blocks;
    kst.st_atime_sec = hs->atime_sec;
    kst.st_atime_nsec = hs->atime_nsec;
    kst.st_mtime_sec = hs->mtime_sec;
    kst.st_mtime_nsec = hs->mtime_nsec;
    kst.st_ctime_sec = hs->ctime_sec;
    kst.st_ctime_nsec = hs->ctime_nsec;
    if (copy_to_user_bytes(&kst, ubuf, sizeof(kst)) < 0)
        return -EFAULT;
    return 0;
}

static int hostfs_prw_fd_check(int fd, bool is_write)
{
    struct ks_host_stat st;
    int64_t rc;

    if (g_file_ops == NULL)
        return -ENOSYS;
    if (g_file_ops->fstat != NULL) {
        rc = g_file_ops->fstat(fd, &st);
        if (rc == -ENOSYS) {
            /* Optional host metadata: keep pread/pwrite usable. */
        } else if (rc < 0) {
            return (int)rc;
        } else {
            int type = (int)(st.mode & KS_S_IFMT);

            if (type == KS_S_IFDIR)
                return is_write ? -EBADF : -EISDIR;
            if (type != KS_S_IFREG)
                return -ESPIPE;
        }
    }
    if (g_file_ops->fcntl != NULL) {
        int64_t flags = g_file_ops->fcntl(fd, KS_F_GETFL, 0);

        if (flags == -ENOSYS) {
            /* Optional host metadata: keep pread/pwrite usable. */
        } else if (flags < 0) {
            return (int)flags;
        } else {
            int acc = (int)flags & KS_O_ACCMODE;

            if (is_write) {
                if (acc == KS_O_RDONLY)
                    return -EBADF;
            } else if (acc == KS_O_WRONLY) {
                return -EBADF;
            }
        }
    }
    return 0;
}

static int64_t hostfs_read_user(int fd, char *ubuf, uint64_t count)
{
    char kbuf[HOSTFS_IO_CHUNK];
    uint64_t done = 0;

    if (count == 0U)
        return 0;
    if (ubuf == NULL)
        return -EFAULT;
    if (!user_range_accessible(ubuf, count))
        return -EFAULT;
    if (g_file_ops == NULL || g_file_ops->read == NULL)
        return -ENOSYS;

    while (done < count) {
        uint64_t want = count - done;
        int64_t rc;

        if (want > sizeof(kbuf))
            want = sizeof(kbuf);
        rc = g_file_ops->read(fd, kbuf, want);
        if (rc < 0)
            return done > 0U ? (int64_t)done : rc;
        if (rc == 0)
            break;
        if ((uint64_t)rc > want)
            rc = (int64_t)want;
        if (copy_to_user_bytes(kbuf, ubuf + done, (uint64_t)rc) < 0)
            return done > 0U ? (int64_t)done : -EFAULT;
        done += (uint64_t)rc;
        if ((uint64_t)rc < want)
            break;
    }
    return (int64_t)done;
}

static int64_t hostfs_write_user(int fd, const char *ubuf, uint64_t count)
{
    char kbuf[HOSTFS_IO_CHUNK];
    uint64_t done = 0;

    if (count == 0U)
        return 0;
    if (ubuf == NULL)
        return -EFAULT;
    if (g_file_ops == NULL || g_file_ops->write == NULL)
        return -ENOSYS;

    while (done < count) {
        uint64_t want = count - done;
        int64_t rc;

        if (want > sizeof(kbuf))
            want = sizeof(kbuf);
        if (copy_from_user_bytes(ubuf + done, kbuf, want) < 0)
            return done > 0U ? (int64_t)done : -EFAULT;
        rc = g_file_ops->write(fd, kbuf, want);
        if (rc < 0)
            return done > 0U ? (int64_t)done : rc;
        if (rc == 0)
            return (int64_t)done;
        if ((uint64_t)rc > want)
            rc = (int64_t)want;
        done += (uint64_t)rc;
        if ((uint64_t)rc < want)
            break;
    }
    return (int64_t)done;
}

void read_handler(uint64_t regs[6], task_t *current)
{
    (void)current;
    regs[0] = (uint64_t)hostfs_read_user((int)(int32_t)regs[0],
                                         (char *)(uintptr_t)regs[1], regs[2]);
}

void write_handler(uint64_t regs[6], task_t *current)
{
    (void)current;
    regs[0] = (uint64_t)hostfs_write_user((int)(int32_t)regs[0],
                                          (const char *)(uintptr_t)regs[1],
                                          regs[2]);
}

void openat_handler(uint64_t regs[6], task_t *current)
{
    char path[HOSTFS_PATH_MAX];
    int flags = hostfs_open_flags_from_user((int)regs[2]);
    int mode = (int)regs[3];
    int64_t rc;

    (void)current;
    if (g_file_ops == NULL || g_file_ops->openat == NULL) {
        hostfs_enosys(regs);
        return;
    }
    HOSTFS_COPY_PATH_OR_RETURN(regs, (const char *)(uintptr_t)regs[1], path);
    if ((flags & KS_O_CREAT) != 0) {
        struct ks_host_task_policy *policy = ks_task_policy();

        if (policy != NULL)
            mode &= ~(int)policy->umask;
    }
    rc = g_file_ops->openat((int)(int32_t)regs[0], path, flags, mode);
    regs[0] = (uint64_t)hostfs_close_if_over_nofile(rc);
}

void close_handler(uint64_t regs[6], task_t *current)
{
    (void)current;
    if (g_file_ops == NULL || g_file_ops->close == NULL) {
        hostfs_enosys(regs);
        return;
    }
    regs[0] = (uint64_t)g_file_ops->close((int)(int32_t)regs[0]);
}

void lseek_handler(uint64_t regs[6], task_t *current)
{
    (void)current;
    if (g_file_ops == NULL || g_file_ops->lseek == NULL) {
        hostfs_enosys(regs);
        return;
    }
    regs[0] = (uint64_t)g_file_ops->lseek((int)(int32_t)regs[0],
                                          (int64_t)regs[1],
                                          (int)(int32_t)regs[2]);
}

void fstat_handler(uint64_t regs[6], task_t *current)
{
    struct ks_host_stat hs;
    int64_t rc;

    (void)current;
    if (regs[1] == 0U) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    if (g_file_ops == NULL || g_file_ops->fstat == NULL) {
        hostfs_enosys(regs);
        return;
    }
    rc = g_file_ops->fstat((int)(int32_t)regs[0], &hs);
    if (rc < 0) {
        regs[0] = (uint64_t)rc;
        return;
    }
    if (hostfs_stat_to_user(&hs, (void *)(uintptr_t)regs[1]) < 0) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    regs[0] = 0;
}

void newfstatat_handler(uint64_t regs[6], task_t *current)
{
    char path[HOSTFS_PATH_MAX];
    struct ks_host_stat hs;
    int64_t rc;

    (void)current;
    if (regs[2] == 0U) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    if (g_file_ops == NULL || g_file_ops->newfstatat == NULL) {
        hostfs_enosys(regs);
        return;
    }
    HOSTFS_COPY_PATH_OR_RETURN(regs, (const char *)(uintptr_t)regs[1], path);
    if (path[0] == '\0') {
        if (g_file_ops->fstat == NULL) {
            hostfs_enosys(regs);
            return;
        }
        rc = g_file_ops->fstat((int)(int32_t)regs[0], &hs);
    } else {
        rc = g_file_ops->newfstatat((int)(int32_t)regs[0], path, &hs,
                                    (int)(int32_t)regs[3]);
    }
    if (rc < 0) {
        regs[0] = (uint64_t)rc;
        return;
    }
    if (hostfs_stat_to_user(&hs, (void *)(uintptr_t)regs[2]) < 0) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    regs[0] = 0;
}

static void hostfs_statfs_to_kernel(const struct ks_host_statfs *h,
                                   struct kernel_statfs *k)
{
    k->f_type = h->f_type;
    k->f_bsize = h->f_bsize;
    k->f_blocks = h->f_blocks;
    k->f_bfree = h->f_bfree;
    k->f_bavail = h->f_bavail;
    k->f_files = h->f_files;
    k->f_ffree = h->f_ffree;
    k->f_fsid[0] = h->f_fsid[0];
    k->f_fsid[1] = h->f_fsid[1];
    k->f_namelen = h->f_namelen;
    k->f_frsize = h->f_frsize;
    k->f_flags = h->f_flags;
    for (int i = 0; i < 4; i++)
        k->f_spare[i] = h->f_spare[i];
}

void hostfs_statfs_handler(uint64_t regs[6], uint64_t syscall_num)
{
    char path[HOSTFS_PATH_MAX];
    struct ks_host_statfs hs;
    struct kernel_statfs ks;
    int64_t rc;
    bool is_path = syscall_num == 43U || syscall_num == 137U;

    _Static_assert(sizeof(struct ks_host_statfs) ==
                       sizeof(struct kernel_statfs),
                   "host statfs ABI mismatch");
    if (g_file_ops == NULL) {
        hostfs_enosys(regs);
        return;
    }
    memset(&hs, 0, sizeof(hs));
    if (is_path) {
        if (g_file_ops->statfs == NULL) {
            hostfs_enosys(regs);
            return;
        }
        HOSTFS_COPY_PATH_OR_RETURN(regs, (const char *)(uintptr_t)regs[0], path);
        rc = g_file_ops->statfs(path, &hs);
    } else {
        if (g_file_ops->fstatfs == NULL) {
            hostfs_enosys(regs);
            return;
        }
        rc = g_file_ops->fstatfs((int)(int32_t)regs[0], &hs);
    }
    if (rc < 0) {
        regs[0] = (uint64_t)rc;
        return;
    }
    if (regs[1] == 0U) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    memset(&ks, 0, sizeof(ks));
    hostfs_statfs_to_kernel(&hs, &ks);
    if (copy_to_user_bytes(&ks, (void *)(uintptr_t)regs[1],
                           sizeof(ks)) < 0) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    regs[0] = 0;
}

void getcwd_handler(uint64_t regs[6], task_t *current)
{
    char kbuf[HOSTFS_PATH_MAX];
    char *ubuf = (char *)(uintptr_t)regs[0];
    uint64_t usize = regs[1];
    uint64_t ksize;
    int64_t rc;

    (void)current;
    if (g_file_ops == NULL || g_file_ops->getcwd == NULL) {
        hostfs_enosys(regs);
        return;
    }
    if (ubuf == NULL) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    if (usize == 0U) {
        regs[0] = (uint64_t)(int64_t)-EINVAL;
        return;
    }
    ksize = usize;
    if (ksize > sizeof(kbuf))
        ksize = sizeof(kbuf);
    rc = g_file_ops->getcwd(kbuf, ksize);
    if (rc < 0) {
        regs[0] = (uint64_t)rc;
        return;
    }
    if (rc == 0 || (uint64_t)rc > sizeof(kbuf) || (uint64_t)rc > usize) {
        regs[0] = (uint64_t)(int64_t)-ERANGE;
        return;
    }
    if (copy_to_user_bytes(kbuf, ubuf, (uint64_t)rc) < 0) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    regs[0] = (uint64_t)rc;
}

void chdir_handler(uint64_t regs[6], task_t *current)
{
    char path[HOSTFS_PATH_MAX];

    (void)current;
    if (g_file_ops == NULL || g_file_ops->chdir == NULL) {
        hostfs_enosys(regs);
        return;
    }
    HOSTFS_COPY_PATH_OR_RETURN(regs, (const char *)(uintptr_t)regs[0], path);
    regs[0] = (uint64_t)g_file_ops->chdir(path);
}

void faccessat_handler(uint64_t regs[6], task_t *current)
{
    char path[HOSTFS_PATH_MAX];

    (void)current;
    if (g_file_ops == NULL || g_file_ops->faccessat == NULL) {
        hostfs_enosys(regs);
        return;
    }
    HOSTFS_COPY_PATH_OR_RETURN(regs, (const char *)(uintptr_t)regs[1], path);
    regs[0] = (uint64_t)g_file_ops->faccessat((int)(int32_t)regs[0], path,
                                              (int)regs[2], 0);
}

void unlinkat_handler(uint64_t regs[6], task_t *current)
{
    char path[HOSTFS_PATH_MAX];

    (void)current;
    if (g_file_ops == NULL || g_file_ops->unlinkat == NULL) {
        hostfs_enosys(regs);
        return;
    }
    HOSTFS_COPY_PATH_OR_RETURN(regs, (const char *)(uintptr_t)regs[1], path);
    regs[0] = (uint64_t)g_file_ops->unlinkat((int)(int32_t)regs[0], path,
                                             (int)(int32_t)regs[2]);
}

static void hostfs_rename_common(uint64_t regs[6], int flags)
{
    char oldpath[HOSTFS_PATH_MAX];
    char newpath[HOSTFS_PATH_MAX];

    if (g_file_ops == NULL || g_file_ops->renameat2 == NULL) {
        hostfs_enosys(regs);
        return;
    }
    HOSTFS_COPY_PATH_OR_RETURN(regs, (const char *)(uintptr_t)regs[1], oldpath);
    HOSTFS_COPY_PATH_OR_RETURN(regs, (const char *)(uintptr_t)regs[3], newpath);
    regs[0] = (uint64_t)g_file_ops->renameat2((int)(int32_t)regs[0], oldpath,
                                              (int)(int32_t)regs[2], newpath, flags);
}

void renameat_handler(uint64_t regs[6], task_t *current)
{
    (void)current;
    hostfs_rename_common(regs, 0);
}

void renameat2_handler(uint64_t regs[6], task_t *current)
{
    (void)current;
    hostfs_rename_common(regs, (int)(int32_t)regs[4]);
}

void dup_handler(uint64_t regs[6], task_t *current)
{
    (void)current;
    if (g_file_ops == NULL || g_file_ops->dup == NULL) {
        hostfs_enosys(regs);
        return;
    }
    regs[0] = (uint64_t)hostfs_close_if_over_nofile(
        g_file_ops->dup((int)(int32_t)regs[0]));
}

void dup3_handler(uint64_t regs[6], task_t *current)
{
    int oldfd = (int)(int32_t)regs[0];
    int newfd = (int)(int32_t)regs[1];
    int flags = (int)(int32_t)regs[2];

    (void)current;
    /* Linux dup3 accepts only O_CLOEXEC in flags and rejects oldfd==newfd. */
    if ((flags & ~KS_O_CLOEXEC) != 0 || oldfd == newfd) {
        regs[0] = (uint64_t)(int64_t)-EINVAL;
        return;
    }
    if (hostfs_fd_over_nofile(newfd)) {
        regs[0] = (uint64_t)(int64_t)-EBADF;
        return;
    }
    if (g_file_ops == NULL || g_file_ops->dup3 == NULL) {
        hostfs_enosys(regs);
        return;
    }
    regs[0] = (uint64_t)g_file_ops->dup3(oldfd, newfd, flags);
}

void hostfs_mkdirat_handler(uint64_t regs[6], task_t *current)
{
    char path[HOSTFS_PATH_MAX];
    int mode = (int)regs[2];

    (void)current;
    if (g_file_ops == NULL || g_file_ops->mkdirat == NULL) {
        hostfs_enosys(regs);
        return;
    }
    HOSTFS_COPY_PATH_OR_RETURN(regs, (const char *)(uintptr_t)regs[1], path);
    {
        struct ks_host_task_policy *policy = ks_task_policy();

        if (policy != NULL)
            mode &= ~(int)policy->umask;
    }
    regs[0] = (uint64_t)g_file_ops->mkdirat((int)(int32_t)regs[0], path, mode);
}

void hostfs_ftruncate_handler(uint64_t regs[6], task_t *current)
{
    int fd = (int)(int32_t)regs[0];
    int64_t length = (int64_t)regs[1];
    int64_t rc;

    (void)current;
    if (g_file_ops == NULL || g_file_ops->ftruncate == NULL) {
        hostfs_enosys(regs);
        return;
    }
    if (g_file_ops->fstat != NULL) {
        struct ks_host_stat st;

        rc = g_file_ops->fstat(fd, &st);
        if (rc < 0) {
            regs[0] = (uint64_t)rc;
            return;
        }
        if ((st.mode & KS_S_IFMT) != KS_S_IFREG) {
            regs[0] = (uint64_t)(int64_t)-EINVAL;
            return;
        }
    }
    if (length < 0) {
        regs[0] = (uint64_t)(int64_t)-EINVAL;
        return;
    }
    if (g_file_ops->fcntl != NULL) {
        int64_t flags = g_file_ops->fcntl(fd, KS_F_GETFL, 0);

        if (flags < 0 && flags != -ENOSYS) {
            regs[0] = (uint64_t)flags;
            return;
        }
        if (flags >= 0 && ((int)flags & KS_O_ACCMODE) == KS_O_RDONLY) {
            regs[0] = (uint64_t)(int64_t)-EINVAL;
            return;
        }
    }
    regs[0] = (uint64_t)g_file_ops->ftruncate(fd, length);
}

void hostfs_fsync_handler(uint64_t regs[6], uint64_t syscall_num)
{
    int fd = (int)(int32_t)regs[0];
    int64_t rc = -ENOSYS;

    if (g_file_ops != NULL) {
        if (syscall_num == LINUX_SYS_FDATASYNC) {
            if (g_file_ops->fdatasync != NULL)
                rc = g_file_ops->fdatasync(fd);
            else if (g_file_ops->fsync != NULL)
                rc = g_file_ops->fsync(fd);
        } else if (g_file_ops->fsync != NULL) {
            rc = g_file_ops->fsync(fd);
        }
    }
    regs[0] = (uint64_t)rc;
}

static int64_t hostfs_readv(int fd, uint64_t uiov, int iovcnt)
{
    uint64_t total = 0U;

    if (iovcnt < 0 || iovcnt > HOSTFS_IOV_MAX)
        return -EINVAL;
    if (iovcnt == 0)
        return 0;
    if (uiov == 0U)
        return -EFAULT;

    for (int i = 0; i < iovcnt; i++) {
        struct kernel_iovec iov;
        int64_t rc;

        if (copy_from_user_bytes((const void *)(uintptr_t)(uiov +
                                 (uint64_t)i * sizeof(iov)),
                                 &iov, sizeof(iov)) < 0)
            return total > 0U ? (int64_t)total : -EFAULT;
        if (iov.iov_len > (1ULL << 31))
            return total > 0U ? (int64_t)total : -EINVAL;
        if (iov.iov_len == 0U)
            continue;
        if (iov.iov_base == 0U ||
            !user_range_accessible((const void *)(uintptr_t)iov.iov_base,
                                   iov.iov_len))
            return total > 0U ? (int64_t)total : -EFAULT;
        rc = hostfs_read_user(fd, (char *)(uintptr_t)iov.iov_base,
                              iov.iov_len);
        if (rc < 0)
            return total > 0U ? (int64_t)total : rc;
        total += (uint64_t)rc;
        if ((uint64_t)rc < iov.iov_len)
            break;
    }
    return (int64_t)total;
}

static int64_t hostfs_writev(int fd, uint64_t uiov, int iovcnt)
{
    uint64_t total = 0U;

    if (iovcnt < 0 || iovcnt > HOSTFS_IOV_MAX)
        return -EINVAL;
    if (iovcnt == 0)
        return 0;
    if (uiov == 0U)
        return -EFAULT;

    for (int i = 0; i < iovcnt; i++) {
        struct kernel_iovec iov;
        int64_t rc;

        if (copy_from_user_bytes((const void *)(uintptr_t)(uiov +
                                 (uint64_t)i * sizeof(iov)),
                                 &iov, sizeof(iov)) < 0)
            return total > 0U ? (int64_t)total : -EFAULT;
        if (iov.iov_len > (1ULL << 31))
            return total > 0U ? (int64_t)total : -EINVAL;
        if (iov.iov_len == 0U)
            continue;
        if (iov.iov_base == 0U ||
            !user_range_accessible((const void *)(uintptr_t)iov.iov_base,
                                   iov.iov_len))
            return total > 0U ? (int64_t)total : -EFAULT;
        rc = hostfs_write_user(fd, (const char *)(uintptr_t)iov.iov_base,
                               iov.iov_len);
        if (rc < 0)
            return total > 0U ? (int64_t)total : rc;
        total += (uint64_t)rc;
        if ((uint64_t)rc < iov.iov_len)
            break;
    }
    return (int64_t)total;
}

static int64_t hostfs_pread_user(int fd, char *ubuf, uint64_t count,
                                 int64_t offset)
{
    int64_t saved;
    int64_t rc;
    int64_t restore;

    if (count == 0U)
        return 0;
    if (ubuf == NULL)
        return -EFAULT;
    if (offset < 0)
        return -EINVAL;
    if (g_file_ops == NULL || g_file_ops->lseek == NULL ||
        g_file_ops->read == NULL)
        return -ENOSYS;
    {
        int ferr = hostfs_prw_fd_check(fd, false);

        if (ferr < 0)
            return ferr;
    }

    saved = g_file_ops->lseek(fd, 0, KS_SEEK_CUR);
    if (saved < 0)
        return saved;
    rc = g_file_ops->lseek(fd, offset, KS_SEEK_SET);
    if (rc < 0)
        return rc;
    rc = hostfs_read_user(fd, ubuf, count);
    restore = g_file_ops->lseek(fd, saved, KS_SEEK_SET);
    if (rc < 0)
        return rc;
    if (restore < 0)
        return restore;
    return rc;
}

static int64_t hostfs_pwrite_user(int fd, const char *ubuf, uint64_t count,
                                  int64_t offset)
{
    int64_t saved;
    int64_t rc;
    int64_t restore;

    if (count == 0U)
        return 0;
    if (ubuf == NULL)
        return -EFAULT;
    if (offset < 0)
        return -EINVAL;
    if (g_file_ops == NULL || g_file_ops->lseek == NULL ||
        g_file_ops->write == NULL)
        return -ENOSYS;
    {
        int ferr = hostfs_prw_fd_check(fd, true);

        if (ferr < 0)
            return ferr;
    }

    saved = g_file_ops->lseek(fd, 0, KS_SEEK_CUR);
    if (saved < 0)
        return saved;
    rc = g_file_ops->lseek(fd, offset, KS_SEEK_SET);
    if (rc < 0)
        return rc;
    rc = hostfs_write_user(fd, ubuf, count);
    restore = g_file_ops->lseek(fd, saved, KS_SEEK_SET);
    if (rc < 0)
        return rc;
    if (restore < 0)
        return restore;
    return rc;
}

void readv_handler(uint64_t regs[6], task_t *current)
{
    (void)current;
    regs[0] = (uint64_t)hostfs_readv((int)(int32_t)regs[0], regs[1],
                                     (int)(int32_t)regs[2]);
}

void writev_handler(uint64_t regs[6], task_t *current)
{
    (void)current;
    regs[0] = (uint64_t)hostfs_writev((int)(int32_t)regs[0], regs[1],
                                      (int)(int32_t)regs[2]);
}

void pread64_handler(uint64_t regs[6], task_t *current)
{
    (void)current;
    regs[0] = (uint64_t)hostfs_pread_user((int)(int32_t)regs[0],
                                          (char *)(uintptr_t)regs[1],
                                          regs[2], (int64_t)regs[3]);
}

void pwrite64_handler(uint64_t regs[6], task_t *current)
{
    (void)current;
    regs[0] = (uint64_t)hostfs_pwrite_user((int)(int32_t)regs[0],
                                           (const char *)(uintptr_t)regs[1],
                                           regs[2], (int64_t)regs[3]);
}

/* ── Not yet host-ported: explicit ENOSYS instead of fake success ───── */

void fcntl_handler(uint64_t regs[6], task_t *current)
{
    int cmd = (int)(int32_t)regs[1];
    int64_t rc;

    (void)current;
    if (g_file_ops == NULL || g_file_ops->fcntl == NULL) {
        hostfs_enosys(regs);
        return;
    }
    rc = g_file_ops->fcntl((int)(int32_t)regs[0], cmd, regs[2]);
    if (cmd == KS_F_DUPFD || cmd == KS_F_DUPFD_CLOEXEC)
        rc = hostfs_close_if_over_nofile(rc);
    regs[0] = (uint64_t)rc;
}

void pipe2_handler(uint64_t regs[6], task_t *current)
{
    void *ufds = (void *)(uintptr_t)regs[0];
    int flags = hostfs_open_flags_from_user((int)(int32_t)regs[1]);
    int kfds[2];
    int64_t rc;

    (void)current;
    if (g_file_ops == NULL || g_file_ops->pipe2 == NULL) {
        hostfs_enosys(regs);
        return;
    }
    if (!user_range_accessible(ufds, sizeof(kfds))) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    if ((flags & ~(KS_O_CLOEXEC | KS_O_NONBLOCK | KS_O_DIRECT)) != 0) {
        regs[0] = (uint64_t)(int64_t)-EINVAL;
        return;
    }
    rc = g_file_ops->pipe2(kfds, flags);
    if (rc < 0) {
        regs[0] = (uint64_t)rc;
        return;
    }
    if (hostfs_fd_over_nofile(kfds[0]) || hostfs_fd_over_nofile(kfds[1])) {
        if (g_file_ops->close != NULL) {
            (void)g_file_ops->close(kfds[0]);
            (void)g_file_ops->close(kfds[1]);
        }
        regs[0] = (uint64_t)(int64_t)-EMFILE;
        return;
    }
    if (copy_to_user_bytes(kfds, ufds, sizeof(kfds)) < 0) {
        if (g_file_ops->close != NULL) {
            (void)g_file_ops->close(kfds[0]);
            (void)g_file_ops->close(kfds[1]);
        }
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    regs[0] = 0;
}

void getdents64_handler(uint64_t regs[6], task_t *current)
{
    char kbuf[HOSTFS_DENTS_CHUNK];
    void *ubuf = (void *)(uintptr_t)regs[1];
    uint64_t count = regs[2];
    uint64_t want;
    int64_t rc;

    (void)current;
    if (g_file_ops == NULL || g_file_ops->getdents64 == NULL) {
        hostfs_enosys(regs);
        return;
    }
    if (count < 32U) {
        regs[0] = (uint64_t)(int64_t)-EINVAL;
        return;
    }
    want = count > sizeof(kbuf) ? sizeof(kbuf) : count;
    if (ubuf == NULL || !user_range_accessible(ubuf, want)) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    rc = g_file_ops->getdents64((int)(int32_t)regs[0], kbuf, want);
    if (rc < 0) {
        regs[0] = (uint64_t)rc;
        return;
    }
    if ((uint64_t)rc > want)
        rc = (int64_t)want;
    if (rc > 0 && copy_to_user_bytes(kbuf, ubuf, (uint64_t)rc) < 0) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    regs[0] = (uint64_t)rc;
}

void readlinkat_handler(uint64_t regs[6], task_t *current)
{
    char path[HOSTFS_PATH_MAX];
    char buf[HOSTFS_READLINK_MAX];
    uint64_t len;
    int64_t rc;

    (void)current;
    if (g_file_ops == NULL || g_file_ops->readlinkat == NULL) {
        hostfs_enosys(regs);
        return;
    }
    if (regs[2] == 0U) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    if (regs[3] == 0U) {
        regs[0] = (uint64_t)(int64_t)-EINVAL;
        return;
    }
    HOSTFS_COPY_PATH_OR_RETURN(regs, (const char *)(uintptr_t)regs[1], path);
    len = regs[3];
    if (len > HOSTFS_READLINK_MAX)
        len = HOSTFS_READLINK_MAX;
    rc = g_file_ops->readlinkat((int)(int32_t)regs[0], path, buf, len);
    if (rc < 0) {
        regs[0] = (uint64_t)rc;
        return;
    }
    if ((uint64_t)rc > len)
        rc = (int64_t)len;
    if (copy_to_user_bytes(buf, (void *)(uintptr_t)regs[2],
                           (uint32_t)rc) < 0) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    regs[0] = (uint64_t)rc;
}

static int64_t hostfs_pread_kbuf(int fd, void *kbuf, uint64_t count,
                                 int64_t offset)
{
    int64_t saved;
    int64_t rc;
    int64_t restore;

    if (g_file_ops == NULL || g_file_ops->lseek == NULL ||
        g_file_ops->read == NULL)
        return -ENOSYS;
    saved = g_file_ops->lseek(fd, 0, KS_SEEK_CUR);
    if (saved < 0)
        return saved;
    rc = g_file_ops->lseek(fd, offset, KS_SEEK_SET);
    if (rc < 0)
        return rc;
    rc = g_file_ops->read(fd, kbuf, count);
    restore = g_file_ops->lseek(fd, saved, KS_SEEK_SET);
    if (rc < 0)
        return rc;
    if (restore < 0)
        return restore;
    return rc;
}

void sendfile_handler(uint64_t regs[6], task_t *current)
{
    int out_fd = (int)(int32_t)regs[0];
    int in_fd = (int)(int32_t)regs[1];
    uint64_t uoff = regs[2];
    uint64_t count = regs[3];
    char sbuf[HOSTFS_IO_CHUNK];
    uint64_t off = 0U;
    int64_t total = 0;
    bool have_off;

    (void)current;
    if (g_file_ops == NULL || g_file_ops->fstat == NULL ||
        g_file_ops->read == NULL || g_file_ops->write == NULL) {
        hostfs_enosys(regs);
        return;
    }
    {
        struct ks_host_stat st;

        if (g_file_ops->fstat(in_fd, &st) < 0 ||
            (st.mode & KS_S_IFMT) != KS_S_IFREG) {
            regs[0] = (uint64_t)(int64_t)-EINVAL;
            return;
        }
    }
    have_off = uoff != 0U;
    if (have_off &&
        copy_from_user_bytes((const void *)(uintptr_t)uoff, &off,
                             sizeof(off)) < 0) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    while (total >= 0 && (uint64_t)total < count) {
        uint64_t want = count - (uint64_t)total;
        int64_t nr;
        int64_t wr;

        if (want > sizeof(sbuf))
            want = sizeof(sbuf);
        if (have_off) {
            nr = hostfs_pread_kbuf(in_fd, sbuf, want, (int64_t)off);
        } else {
            nr = g_file_ops->read(in_fd, sbuf, want);
        }
        if (nr <= 0)
            break;
        wr = g_file_ops->write(out_fd, sbuf, (uint64_t)nr);
        if (wr < 0) {
            if (total == 0)
                total = wr;
            break;
        }
        total += wr;
        if (wr < nr)
            break;
        if (have_off)
            off += (uint64_t)nr;
    }
    if (have_off &&
        copy_to_user_bytes(&off, (void *)(uintptr_t)uoff, sizeof(off)) < 0) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    regs[0] = (uint64_t)total;
}

void mknod_handler(uint64_t regs[6], task_t *current, bool at)
{
    char path[HOSTFS_PATH_MAX];
    int dirfd;
    int mode;
    uint64_t dev;

    (void)current;
    if (g_file_ops == NULL || g_file_ops->mknodat == NULL) {
        hostfs_enosys(regs);
        return;
    }
    if (at) {
        dirfd = (int)(int32_t)regs[0];
        mode = (int)(int32_t)regs[2];
        dev = regs[3];
        HOSTFS_COPY_PATH_OR_RETURN(regs, (const char *)(uintptr_t)regs[1], path);
    } else {
        dirfd = AT_FDCWD;
        mode = (int)(int32_t)regs[1];
        dev = regs[2];
        HOSTFS_COPY_PATH_OR_RETURN(regs, (const char *)(uintptr_t)regs[0], path);
    }
    regs[0] = (uint64_t)g_file_ops->mknodat(dirfd, path, mode, dev);
}

void linkat_handler(uint64_t regs[6], task_t *current)
{
    char oldpath[HOSTFS_PATH_MAX];
    char newpath[HOSTFS_PATH_MAX];

    (void)current;
    if (g_file_ops == NULL || g_file_ops->linkat == NULL) {
        /* Preserve the historical fallback expected by dropbear. */
        regs[0] = (uint64_t)(int64_t)-EPERM;
        return;
    }
    HOSTFS_COPY_PATH_OR_RETURN(regs, (const char *)(uintptr_t)regs[1], oldpath);
    HOSTFS_COPY_PATH_OR_RETURN(regs, (const char *)(uintptr_t)regs[3], newpath);
    regs[0] = (uint64_t)g_file_ops->linkat(
        (int)(int32_t)regs[0], oldpath, (int)(int32_t)regs[2], newpath,
        (int)(int32_t)regs[4]);
}

void symlinkat_handler(uint64_t regs[6], task_t *current)
{
    char target[HOSTFS_PATH_MAX];
    char linkpath[HOSTFS_PATH_MAX];

    (void)current;
    if (g_file_ops == NULL || g_file_ops->symlinkat == NULL) {
        hostfs_enosys(regs);
        return;
    }
    HOSTFS_COPY_PATH_OR_RETURN(regs, (const char *)(uintptr_t)regs[0], target);
    HOSTFS_COPY_PATH_OR_RETURN(regs, (const char *)(uintptr_t)regs[2], linkpath);
    regs[0] = (uint64_t)g_file_ops->symlinkat(
        target, (int)(int32_t)regs[1], linkpath);
}

static void hostfs_termios_to_kernel(const struct ks_host_termios *h,
                                     struct kernel_termios *k)
{
    k->c_iflag = h->c_iflag;
    k->c_oflag = h->c_oflag;
    k->c_cflag = h->c_cflag;
    k->c_lflag = h->c_lflag;
    k->c_line = h->c_line;
    memcpy(k->c_cc, h->c_cc, sizeof(k->c_cc));
}

static void hostfs_termios_from_kernel(const struct kernel_termios *k,
                                       struct ks_host_termios *h)
{
    h->c_iflag = k->c_iflag;
    h->c_oflag = k->c_oflag;
    h->c_cflag = k->c_cflag;
    h->c_lflag = k->c_lflag;
    h->c_line = k->c_line;
    memcpy(h->c_cc, k->c_cc, sizeof(h->c_cc));
}

void ioctl_handler(uint64_t regs[6], task_t *current)
{
    int fd = (int)(int32_t)regs[0];
    uint32_t request = (uint32_t)regs[1];
    void *uarg = (void *)(uintptr_t)regs[2];

    (void)current;
    if (request == (uint32_t)FIONBIO) {
        int on;
        int64_t flags;

        if (uarg == NULL ||
            copy_from_user_bytes(uarg, &on, sizeof(on)) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
        if (g_file_ops == NULL || g_file_ops->fcntl == NULL) {
            hostfs_enosys(regs);
            return;
        }
        flags = g_file_ops->fcntl(fd, KS_F_GETFL, 0U);
        if (flags < 0) {
            regs[0] = (uint64_t)flags;
            return;
        }
        if (on)
            flags |= KS_O_NONBLOCK;
        else
            flags &= ~KS_O_NONBLOCK;
        regs[0] = (uint64_t)g_file_ops->fcntl(fd,
                                              KS_F_SETFL,
                                              (uint64_t)flags);
        return;
    }

    if (request == (uint32_t)TIOCGPGRP) {
        int pgrp = 0;
        int64_t rc = -ENOTTY;

        if (uarg == NULL) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
        if (g_file_ops != NULL && g_file_ops->ioctl != NULL) {
            rc = g_file_ops->ioctl(fd, request, &pgrp, sizeof(pgrp));
            if (rc >= 0) {
                if (copy_to_user_bytes(&pgrp, uarg, sizeof(pgrp)) < 0) {
                    regs[0] = (uint64_t)(int64_t)-EFAULT;
                    return;
                }
                regs[0] = 0;
                return;
            }
            if (rc != -ENOTTY && rc != -ENOSYS) {
                regs[0] = (uint64_t)rc;
                return;
            }
        }
        if (g_hostfs_fg_pgid != 0U) {
            pgrp = (int)g_hostfs_fg_pgid;
        } else {
            uint32_t pgid = 0U;

            if (ks_getpgid(0, &pgid) == 0)
                pgrp = (int)pgid;
        }
        if (copy_to_user_bytes(&pgrp, uarg, sizeof(pgrp)) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
        regs[0] = 0;
        return;
    }
    if (request == (uint32_t)TIOCSPGRP) {
        int pgrp;
        int64_t rc;

        if (uarg == NULL ||
            copy_from_user_bytes(uarg, &pgrp, sizeof(pgrp)) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
        if (g_file_ops != NULL && g_file_ops->ioctl != NULL) {
            rc = g_file_ops->ioctl(fd, request, &pgrp, sizeof(pgrp));
            if (rc >= 0) {
                regs[0] = 0;
                return;
            }
            if (rc != -ENOTTY && rc != -ENOSYS) {
                regs[0] = (uint64_t)rc;
                return;
            }
        }
        g_hostfs_fg_pgid = (uint32_t)pgrp;
        regs[0] = 0;
        return;
    }
    if (request == (uint32_t)TIOCSCTTY ||
        request == (uint32_t)TIOCNOTTY) {
        regs[0] = 0;
        return;
    }

    if (g_file_ops == NULL || g_file_ops->ioctl == NULL) {
        hostfs_enosys(regs);
        return;
    }

    if (request == KS_TCGETS) {
        struct ks_host_termios ht;
        struct kernel_termios kt;
        int64_t rc;

        memset(&ht, 0, sizeof(ht));
        rc = g_file_ops->ioctl(fd, request, &ht, sizeof(ht));
        if (rc < 0) {
            regs[0] = (uint64_t)rc;
            return;
        }
        memset(&kt, 0, sizeof(kt));
        hostfs_termios_to_kernel(&ht, &kt);
        if (uarg == NULL ||
            copy_to_user_bytes(&kt, uarg, sizeof(kt)) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
        regs[0] = 0;
        return;
    }
    if (request == KS_TCSETS ||
        request == KS_TCSETSW ||
        request == KS_TCSETSF) {
        struct kernel_termios kt;
        struct ks_host_termios ht;

        if (uarg == NULL ||
            copy_from_user_bytes(uarg, &kt, sizeof(kt)) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
        memset(&ht, 0, sizeof(ht));
        hostfs_termios_from_kernel(&kt, &ht);
        regs[0] = (uint64_t)g_file_ops->ioctl(fd, request, &ht,
                                              sizeof(ht));
        return;
    }
    if (request == KS_TIOCGWINSZ) {
        struct ks_host_winsize hw;
        struct kernel_winsize kw;
        int64_t rc;

        memset(&hw, 0, sizeof(hw));
        rc = g_file_ops->ioctl(fd, request, &hw, sizeof(hw));
        if (rc < 0) {
            regs[0] = (uint64_t)rc;
            return;
        }
        kw.ws_row = hw.ws_row;
        kw.ws_col = hw.ws_col;
        kw.ws_xpixel = hw.ws_xpixel;
        kw.ws_ypixel = hw.ws_ypixel;
        if (uarg == NULL ||
            copy_to_user_bytes(&kw, uarg, sizeof(kw)) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
        regs[0] = 0;
        return;
    }
    if (request == KS_TIOCSWINSZ) {
        struct kernel_winsize kw;
        struct ks_host_winsize hw;

        if (uarg == NULL ||
            copy_from_user_bytes(uarg, &kw, sizeof(kw)) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
        hw.ws_row = kw.ws_row;
        hw.ws_col = kw.ws_col;
        hw.ws_xpixel = kw.ws_xpixel;
        hw.ws_ypixel = kw.ws_ypixel;
        regs[0] = (uint64_t)g_file_ops->ioctl(fd, request, &hw,
                                              sizeof(hw));
        return;
    }

    regs[0] = (uint64_t)(int64_t)-ENOTTY;
}

void poll_handler(uint64_t regs[6], uint64_t syscall_num, task_t *current)
{
    struct ks_host_pollfd kfds[HOSTFS_POLL_MAX];
    uint64_t nfds64 = regs[1];
    uint64_t saved_mask = 0U;
    bool restore_mask;
    int timeout_ms;
    int64_t rc;
    int ready = 0;

    (void)current;
    if (g_file_ops == NULL || g_file_ops->poll == NULL) {
        hostfs_enosys(regs);
        return;
    }
    if (syscall_num == X86_SYS_POLL) {
        timeout_ms = (int)(int32_t)regs[2];
    } else if (syscall_num == LINUX_SYS_PPOLL) {
        if (regs[2] == 0U) {
            timeout_ms = -1;
        } else {
            struct kernel_timespec ts;
            uint64_t ns;
            uint64_t ms;

            if (copy_from_user_bytes((const void *)(uintptr_t)regs[2],
                                     &ts, sizeof(ts)) < 0) {
                regs[0] = (uint64_t)(int64_t)-EFAULT;
                return;
            }
            if (ts.tv_sec < 0 || ts.tv_nsec < 0 || ts.tv_nsec >= 1000000000LL) {
                regs[0] = (uint64_t)(int64_t)-EINVAL;
                return;
            }
            if (ts.tv_sec > 2147483LL) {
                timeout_ms = 0x7FFFFFFF;
            } else {
                ns = (uint64_t)ts.tv_sec * 1000000000ULL +
                     (uint64_t)ts.tv_nsec;
                ms = (ns + 999999ULL) / 1000000ULL;
                timeout_ms = ms > 0x7FFFFFFFULL ? 0x7FFFFFFF
                                                : (int)ms;
            }
        }
    } else {
        hostfs_enosys(regs);
        return;
    }

    if (nfds64 > HOSTFS_POLL_MAX) {
        regs[0] = (uint64_t)(int64_t)-EINVAL;
        return;
    }
    if (nfds64 > 0U) {
        size_t bytes = (size_t)nfds64 * sizeof(kfds[0]);
        if (regs[0] == 0U ||
            copy_from_user_bytes((const void *)(uintptr_t)regs[0],
                                 kfds, bytes) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
        for (uint64_t i = 0U; i < nfds64; i++)
            kfds[i].revents = 0;
    }

    restore_mask = syscall_num == LINUX_SYS_PPOLL && regs[3] != 0U;
    if (restore_mask) {
        saved_mask = ks_signal_mask_get();
        ks_signal_mask_set(0U);
    }
    rc = g_file_ops->poll(kfds, (uint32_t)nfds64, timeout_ms);
    if (restore_mask)
        ks_signal_mask_set(saved_mask);
    if (rc < 0) {
        regs[0] = (uint64_t)rc;
        return;
    }
    for (uint64_t i = 0U; i < nfds64; i++) {
        if (kfds[i].revents != 0U)
            ready++;
    }
    if (nfds64 > 0U &&
        copy_to_user_bytes(kfds, (void *)(uintptr_t)regs[0],
                           (size_t)nfds64 * sizeof(kfds[0])) < 0) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    regs[0] = (uint64_t)(int64_t)ready;
}

struct hostfs_timeval {
    int64_t tv_sec;
    int64_t tv_usec;
};

static bool hostfs_fdset_test(const uint8_t *set, int fd)
{
    return (set[fd >> 3] & (uint8_t)(1U << (fd & 7))) != 0U;
}

static void hostfs_fdset_set(uint8_t *set, int fd)
{
    set[fd >> 3] |= (uint8_t)(1U << (fd & 7));
}

static int hostfs_timeout_ms(int64_t sec, int64_t nsec, int *out)
{
    uint64_t ns;
    uint64_t ms;

    if (sec < 0 || nsec < 0 || nsec >= 1000000000LL)
        return -EINVAL;
    if (sec > 2147483LL) {
        *out = 0x7FFFFFFF;
        return 0;
    }
    ns = (uint64_t)sec * 1000000000ULL + (uint64_t)nsec;
    ms = (ns + 999999ULL) / 1000000ULL;
    *out = ms > 0x7FFFFFFFULL ? 0x7FFFFFFF : (int)ms;
    return 0;
}

static int hostfs_select_timeout(uint64_t syscall_num, uint64_t uptr,
                                 int *timeout_ms)
{
    if (uptr == 0U) {
        *timeout_ms = -1;
        return 0;
    }
    if (syscall_num == X86_SYS_SELECT) {
        struct hostfs_timeval tv;

        if (copy_from_user_bytes((const void *)(uintptr_t)uptr, &tv,
                                 sizeof(tv)) < 0)
            return -EFAULT;
        if (tv.tv_sec < 0 || tv.tv_usec < 0 || tv.tv_usec >= 1000000LL)
            return -EINVAL;
        return hostfs_timeout_ms(tv.tv_sec, tv.tv_usec * 1000LL, timeout_ms);
    } else if (syscall_num == LINUX_SYS_PSELECT6) {
        struct kernel_timespec ts;

        if (copy_from_user_bytes((const void *)(uintptr_t)uptr, &ts,
                                 sizeof(ts)) < 0)
            return -EFAULT;
        return hostfs_timeout_ms(ts.tv_sec, ts.tv_nsec, timeout_ms);
    }
    return -EINVAL;
}

void select_handler(uint64_t regs[6], uint64_t syscall_num, task_t *current)
{
    uint8_t in_r[HOSTFS_SELECT_SET_BYTES];
    uint8_t in_w[HOSTFS_SELECT_SET_BYTES];
    uint8_t in_e[HOSTFS_SELECT_SET_BYTES];
    uint8_t out_r[HOSTFS_SELECT_SET_BYTES];
    uint8_t out_w[HOSTFS_SELECT_SET_BYTES];
    uint8_t out_e[HOSTFS_SELECT_SET_BYTES];
    struct ks_host_pollfd kfds[HOSTFS_POLL_MAX];
    uint64_t urfds = regs[1];
    uint64_t uwfds = regs[2];
    uint64_t uefds = regs[3];
    int nfds = (int)(int32_t)regs[0];
    uint64_t bytes;
    unsigned nk = 0U;
    uint64_t saved_mask = 0U;
    bool restore_mask;
    int timeout_ms;
    int ready = 0;
    int64_t rc;

    (void)current;
    if (nfds < 0 || (uint64_t)nfds > HOSTFS_SELECT_MAX_FDS) {
        regs[0] = (uint64_t)(int64_t)-EINVAL;
        return;
    }
    if (g_file_ops == NULL || g_file_ops->poll == NULL) {
        hostfs_enosys(regs);
        return;
    }
    rc = hostfs_select_timeout(syscall_num, regs[4], &timeout_ms);
    if (rc < 0) {
        regs[0] = (uint64_t)rc;
        return;
    }
    bytes = ((uint64_t)nfds + 7U) / 8U;
    memset(in_r, 0, sizeof(in_r));
    memset(in_w, 0, sizeof(in_w));
    memset(in_e, 0, sizeof(in_e));
    memset(out_r, 0, sizeof(out_r));
    memset(out_w, 0, sizeof(out_w));
    memset(out_e, 0, sizeof(out_e));

    if (bytes > 0U) {
        if (urfds != 0U &&
            copy_from_user_bytes((const void *)(uintptr_t)urfds, in_r,
                                 bytes) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
        if (uwfds != 0U &&
            copy_from_user_bytes((const void *)(uintptr_t)uwfds, in_w,
                                 bytes) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
        if (uefds != 0U &&
            copy_from_user_bytes((const void *)(uintptr_t)uefds, in_e,
                                 bytes) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
    }

    for (int fd = 0; fd < nfds; fd++) {
        bool r = bytes > 0U && hostfs_fdset_test(in_r, fd);
        bool w = bytes > 0U && hostfs_fdset_test(in_w, fd);
        bool e = bytes > 0U && hostfs_fdset_test(in_e, fd);

        if (!r && !w && !e)
            continue;
        if (nk >= HOSTFS_POLL_MAX) {
            regs[0] = (uint64_t)(int64_t)-EINVAL;
            return;
        }
        kfds[nk].fd = fd;
        kfds[nk].events = (uint16_t)((r ? KS_POLLIN : 0U) |
                                     (w ? KS_POLLOUT : 0U) |
                                     (e ? KS_POLLPRI : 0U));
        kfds[nk].revents = 0U;
        nk++;
    }

    restore_mask = syscall_num == LINUX_SYS_PSELECT6 && regs[5] != 0U;
    if (restore_mask) {
        saved_mask = ks_signal_mask_get();
        ks_signal_mask_set(0U);
    }
    rc = g_file_ops->poll(kfds, nk, timeout_ms);
    if (restore_mask)
        ks_signal_mask_set(saved_mask);
    if (rc < 0) {
        regs[0] = (uint64_t)rc;
        return;
    }
    for (unsigned i = 0U; i < nk; i++) {
        if ((kfds[i].revents & KS_POLLNVAL) != 0U) {
            regs[0] = (uint64_t)(int64_t)-EBADF;
            return;
        }
    }
    for (unsigned i = 0U; i < nk; i++) {
        int fd = kfds[i].fd;
        uint16_t rev = kfds[i].revents;

        if (hostfs_fdset_test(in_r, fd) &&
            (rev & (KS_POLLIN | KS_POLLHUP |
                    KS_POLLERR)) != 0U) {
            hostfs_fdset_set(out_r, fd);
            ready++;
        }
        if (hostfs_fdset_test(in_w, fd) &&
            (rev & KS_POLLOUT) != 0U) {
            hostfs_fdset_set(out_w, fd);
            ready++;
        }
        if (hostfs_fdset_test(in_e, fd) &&
            (rev & (KS_POLLPRI | KS_POLLERR |
                    KS_POLLHUP)) != 0U) {
            hostfs_fdset_set(out_e, fd);
            ready++;
        }
    }

    if (bytes > 0U) {
        if (urfds != 0U &&
            copy_to_user_bytes(out_r, (void *)(uintptr_t)urfds, bytes) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
        if (uwfds != 0U &&
            copy_to_user_bytes(out_w, (void *)(uintptr_t)uwfds, bytes) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
        if (uefds != 0U &&
            copy_to_user_bytes(out_e, (void *)(uintptr_t)uefds, bytes) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
    }
    regs[0] = (uint64_t)(int64_t)ready;
}

void epoll_create1_handler(uint64_t regs[6], task_t *current)
{
    int flags = (int)(int32_t)regs[0];

    (void)current;
    if ((flags & ~KS_EPOLL_CLOEXEC) != 0) {
        regs[0] = (uint64_t)(int64_t)-EINVAL;
        return;
    }
    if (g_file_ops == NULL || g_file_ops->epoll_create1 == NULL) {
        hostfs_enosys(regs);
        return;
    }
    regs[0] = (uint64_t)hostfs_close_if_over_nofile(
        g_file_ops->epoll_create1(flags));
}

void epoll_ctl_handler(uint64_t regs[6], task_t *current)
{
    uint32_t events = 0U;
    uint64_t data = 0U;
    int op = (int)(int32_t)regs[1];

    (void)current;
    if (op != KS_EPOLL_CTL_ADD && op != KS_EPOLL_CTL_DEL &&
        op != KS_EPOLL_CTL_MOD) {
        regs[0] = (uint64_t)(int64_t)-EINVAL;
        return;
    }
    if (g_file_ops == NULL || g_file_ops->epoll_ctl == NULL) {
        hostfs_enosys(regs);
        return;
    }
    if (op == KS_EPOLL_CTL_ADD ||
        op == KS_EPOLL_CTL_MOD) {
        struct hostfs_epoll_event_abi ev;

        if (regs[3] == 0U ||
            copy_from_user_bytes((const void *)(uintptr_t)regs[3], &ev,
                                 sizeof(ev)) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
        events = ev.events;
        data = ev.data;
    }
    regs[0] = (uint64_t)g_file_ops->epoll_ctl(
        (int)(int32_t)regs[0], op, (int)(int32_t)regs[2], events, data);
}

void epoll_pwait_handler(uint64_t regs[6], task_t *current)
{
    struct ks_host_epoll_event kevents[HOSTFS_EPOLL_MAX_EVENTS];
    void *uevents = (void *)(uintptr_t)regs[1];
    int maxevents = (int)(int32_t)regs[2];
    int timeout_ms = (int)(int32_t)regs[3];
    uint64_t saved_mask = 0U;
    bool restore_mask = regs[4] != 0U;
    uint64_t bytes;
    int64_t rc;

    (void)current;
    if (g_file_ops == NULL || g_file_ops->epoll_pwait == NULL) {
        hostfs_enosys(regs);
        return;
    }
    if (maxevents <= 0 || uevents == NULL) {
        regs[0] = (uint64_t)(int64_t)-EINVAL;
        return;
    }
    if (maxevents > HOSTFS_EPOLL_MAX_EVENTS)
        maxevents = HOSTFS_EPOLL_MAX_EVENTS;
    bytes = (uint64_t)maxevents * sizeof(struct hostfs_epoll_event_abi);
    if (!user_range_accessible(uevents, bytes)) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    if (restore_mask) {
        saved_mask = ks_signal_mask_get();
        ks_signal_mask_set(0U);
    }
    rc = g_file_ops->epoll_pwait((int)(int32_t)regs[0], kevents,
                                 maxevents, timeout_ms);
    if (restore_mask)
        ks_signal_mask_set(saved_mask);
    if (rc < 0) {
        regs[0] = (uint64_t)rc;
        return;
    }
    if (rc > maxevents)
        rc = maxevents;
    for (int64_t i = 0; i < rc; i++) {
        struct hostfs_epoll_event_abi ev;

        ev.events = kevents[i].events;
        ev.data = kevents[i].data;
        if (copy_to_user_bytes(&ev,
                               (void *)(uintptr_t)((uint64_t)(uintptr_t)uevents +
                               (uint64_t)i * sizeof(ev)),
                               sizeof(ev)) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
    }
    regs[0] = (uint64_t)rc;
}

void eventfd2_handler(uint64_t regs[6], task_t *current)
{
    int flags = (int)(int32_t)regs[1];

    (void)current;
    if ((flags & ~(KS_EFD_SEMAPHORE | KS_EFD_NONBLOCK |
                   KS_EFD_CLOEXEC)) != 0) {
        regs[0] = (uint64_t)(int64_t)-EINVAL;
        return;
    }
    if (g_file_ops == NULL || g_file_ops->eventfd2 == NULL) {
        hostfs_enosys(regs);
        return;
    }
    regs[0] = (uint64_t)hostfs_close_if_over_nofile(
        g_file_ops->eventfd2((uint32_t)regs[0], flags));
}

void chmod_handler(uint64_t regs[6], task_t *current, bool at)
{
    char path[HOSTFS_PATH_MAX];
    int dirfd;
    int mode;

    (void)current;
    if (g_file_ops == NULL || g_file_ops->chmodat == NULL) {
        hostfs_enosys(regs);
        return;
    }
    if (at) {
        dirfd = (int)(int32_t)regs[0];
        mode = (int)(int32_t)regs[2];
        HOSTFS_COPY_PATH_OR_RETURN(regs, (const char *)(uintptr_t)regs[1], path);
    } else {
        dirfd = AT_FDCWD;
        mode = (int)(int32_t)regs[1];
        HOSTFS_COPY_PATH_OR_RETURN(regs, (const char *)(uintptr_t)regs[0], path);
    }
    regs[0] = (uint64_t)g_file_ops->chmodat(dirfd, path, mode, 0);
}

void chown_handler(uint64_t regs[6], task_t *current, bool at)
{
    char path[HOSTFS_PATH_MAX];
    int dirfd;
    uint32_t uid;
    uint32_t gid;
    int flags;

    (void)current;
    if (g_file_ops == NULL || g_file_ops->chownat == NULL) {
        hostfs_enosys(regs);
        return;
    }
    if (at) {
        dirfd = (int)(int32_t)regs[0];
        uid = (uint32_t)regs[2];
        gid = (uint32_t)regs[3];
        flags = (int)(int32_t)regs[4];
        HOSTFS_COPY_PATH_OR_RETURN(regs, (const char *)(uintptr_t)regs[1], path);
    } else {
        dirfd = AT_FDCWD;
        uid = (uint32_t)regs[1];
        gid = (uint32_t)regs[2];
        flags = 0;
        HOSTFS_COPY_PATH_OR_RETURN(regs, (const char *)(uintptr_t)regs[0], path);
    }
    regs[0] = (uint64_t)g_file_ops->chownat(dirfd, path, uid, gid, flags);
}

void fchmod_handler(uint64_t regs[6], task_t *current)
{
    (void)current;
    if (g_file_ops == NULL || g_file_ops->fchmod == NULL) {
        hostfs_enosys(regs);
        return;
    }
    regs[0] = (uint64_t)g_file_ops->fchmod((int)(int32_t)regs[0],
                                            (int)(int32_t)regs[1]);
}

void fchown_handler(uint64_t regs[6], task_t *current)
{
    (void)current;
    if (g_file_ops == NULL || g_file_ops->fchown == NULL) {
        hostfs_enosys(regs);
        return;
    }
    regs[0] = (uint64_t)g_file_ops->fchown((int)(int32_t)regs[0],
                                            (uint32_t)regs[1],
                                            (uint32_t)regs[2]);
}

void utimensat_handler(uint64_t regs[6], task_t *current)
{
    char path[HOSTFS_PATH_MAX];
    struct ks_host_timespec times[2];
    const struct ks_host_timespec *tp = NULL;

    (void)current;
    if (g_file_ops == NULL || g_file_ops->utimensat == NULL) {
        hostfs_enosys(regs);
        return;
    }
    HOSTFS_COPY_PATH_OR_RETURN(regs, (const char *)(uintptr_t)regs[1], path);
    if (regs[2] != 0U) {
        if (copy_from_user_bytes((const void *)(uintptr_t)regs[2], times,
                                 sizeof(times)) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
        tp = times;
    }
    regs[0] = (uint64_t)g_file_ops->utimensat(
        (int)(int32_t)regs[0], path, tp, (int)(int32_t)regs[3]);
}

void mount_handler(uint64_t regs[6], task_t *current)
{
    char source[HOSTFS_PATH_MAX];
    char target[HOSTFS_PATH_MAX];
    char fstype[32];
    const char *type = NULL;

    (void)current;
    if (g_file_ops == NULL || g_file_ops->mount == NULL) {
        hostfs_enosys(regs);
        return;
    }
    HOSTFS_COPY_PATH_OR_RETURN(regs, (const char *)(uintptr_t)regs[0],
                               source);
    HOSTFS_COPY_PATH_OR_RETURN(regs, (const char *)(uintptr_t)regs[1],
                               target);
    if (regs[2] != 0U) {
        if (copy_string_from_user((const char *)(uintptr_t)regs[2],
                                  fstype, (int)sizeof(fstype)) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
        type = fstype;
    }
    regs[0] = (uint64_t)g_file_ops->mount(source, target, type, regs[3]);
}

void umount2_handler(uint64_t regs[6], task_t *current)
{
    char target[HOSTFS_PATH_MAX];

    (void)current;
    if (g_file_ops == NULL || g_file_ops->umount2 == NULL) {
        hostfs_enosys(regs);
        return;
    }
    HOSTFS_COPY_PATH_OR_RETURN(regs, (const char *)(uintptr_t)regs[0],
                               target);
    regs[0] = (uint64_t)g_file_ops->umount2(target,
                                            (int)(int32_t)regs[1]);
}

#endif /* KS_ENABLE_FS && !KS_ENABLE_NATIVE_FS */
