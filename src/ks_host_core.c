/*
   SPDX-License-Identifier: MIT

   Host-backed core handlers.

   The native core implementation has been removed. These
   symbols keep the syscall switch intact: identity, exit, yield, sleep,
   clone, wait, exec, signals, futex WAIT/WAKE and rlimit/umask/prctl/times
   policy use the host task port; remaining Linux process policy returns
   -ENOSYS until it gets a host interface.
*/
#include "ks_config.h"

#include "syscall_internal.h"
#include "syscall.h"
#include "linux/signal.h"
#include "ks_host.h"
#include "ks_string.h"
#include "ks_abi.h"

static void host_core_enosys(uint64_t regs[6])
{
    regs[0] = (uint64_t)(int64_t)-ENOSYS;
}

void sys_exit(int status)
{
    ks_exit_current(status);
    /*
       A host exit must not return. If a minimal host leaves the callback empty,
       keep the noreturn contract rather than falling back into the syscall
       dispatcher with an exited task.
    */
    for (;;) {
    }
}

void exit_handler(uint64_t regs[6])
{
    sys_exit((int)regs[0]);
}

void exit_group_handler(uint64_t regs[6])
{
    ks_exit_group_current((int)regs[0]);
    for (;;) {
    }
}

void wait_handler(uint64_t regs[6], task_t *me)
{
    uint64_t utime_ns = 0;
    uint64_t stime_ns = 0;
    int exit_code = 0;
    int exit_signal = 0;
    int64_t rc;
    int wait_pid = (int)(int32_t)regs[0];
    int options = (int)regs[2];

    (void)me;
    rc = ks_wait_child(wait_pid, options, &exit_code, &exit_signal,
                       &utime_ns, &stime_ns);
    if (rc <= 0) {
        regs[0] = (uint64_t)rc;
        return;
    }
    if (regs[1] != 0U) {
        int status = exit_signal != 0
                         ? (exit_signal & 0x7F)
                         : ((exit_code & 0xFF) << 8);

        if (copy_to_user_bytes(&status, (void *)(uintptr_t)regs[1],
                               sizeof(status)) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
    }
    if (regs[3] != 0U) {
        uint64_t ru[18] = { 0 };

        ru[0] = utime_ns / 1000000000ULL;
        ru[1] = (utime_ns % 1000000000ULL) / 1000ULL;
        ru[2] = stime_ns / 1000000000ULL;
        ru[3] = (stime_ns % 1000000000ULL) / 1000ULL;
        if (copy_to_user_bytes(ru, (void *)(uintptr_t)regs[3],
                               sizeof(ru)) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
    }
    regs[0] = (uint64_t)rc;
}

#if KS_ENABLE_EXEC
#define HOST_EXEC_ARG_BUF_SIZE (64U * 1024U)
#define HOST_EXEC_ENV_BUF_SIZE (32U * 1024U)
#define HOST_EXEC_MAX_ARGC 512U
#define HOST_EXEC_MAX_ENVC 128U

/*
   Copy a user argv/envp vector into one private kernel buffer. This mirrors
   the verified native exec_copy_vector(): no per-argument length cap, no
   shared per-CPU buffer, and explicit E2BIG when a vector is too long.
*/
static int hostcore_copy_vector(uint64_t uvec, char *out[], uint32_t max,
                                char *store, uint64_t store_size)
{
    uint64_t used = 0U;
    uint32_t n = 0U;

    if (uvec == 0U) {
        out[0] = NULL;
        return 0;
    }
    while (n < max) {
        uint64_t uarg = 0U;
        int len;
        char tail = 0;

        if (copy_from_user_bytes(
                (const void *)(uintptr_t)(uvec + (uint64_t)n * 8U),
                &uarg, sizeof(uarg)) < 0)
            return -EFAULT;
        if (uarg == 0U)
            break;
        if (store_size < used + 2U)
            return -E2BIG;
        {
            uint64_t cap = store_size - used;

            if (cap > (uint64_t)INT32_MAX)
                cap = (uint64_t)INT32_MAX;
            len = copy_string_from_user(
                (const char *)(uintptr_t)uarg, store + used, (int)cap);
            if (len < 0)
                return -EFAULT;
            if ((uint64_t)len == cap - 1U) {
                if (copy_from_user_bytes(
                        (const void *)(uintptr_t)(uarg + (uint64_t)len),
                        &tail, 1U) < 0)
                    return -EFAULT;
                if (tail != '\0')
                    return -E2BIG;
            }
        }
        out[n++] = store + used;
        used += (uint64_t)len + 1U;
    }
    if (n == max) {
        uint64_t extra = 0U;

        if (copy_from_user_bytes(
                (const void *)(uintptr_t)(uvec + (uint64_t)n * 8U),
                &extra, sizeof(extra)) < 0)
            return -EFAULT;
        if (extra != 0U)
            return -E2BIG;
    }
    out[n] = NULL;
    return 0;
}

static int64_t hostcore_exec_common(int dirfd, uint64_t upath,
                                    uint64_t uargv, uint64_t uenvp,
                                    uint64_t flags, trap_frame_t *frame)
{
    char path[512];
    char *arg_store = NULL;
    char *env_store = NULL;
    char **arg_ptrs = NULL;
    char **env_ptrs = NULL;
    int64_t rc;

    if (copy_string_from_user((const char *)(uintptr_t)upath, path,
                              (int)sizeof(path)) < 0)
        return -EFAULT;
    if ((flags & AT_EMPTY_PATH) != 0U && path[0] != '\0')
        return -EINVAL;

    arg_store = ks_alloc(HOST_EXEC_ARG_BUF_SIZE);
    arg_ptrs = ks_alloc((HOST_EXEC_MAX_ARGC + 1U) * sizeof(char *));
    env_store = ks_alloc(HOST_EXEC_ENV_BUF_SIZE);
    env_ptrs = ks_alloc((HOST_EXEC_MAX_ENVC + 1U) * sizeof(char *));
    if (arg_store == NULL || arg_ptrs == NULL || env_store == NULL ||
        env_ptrs == NULL) {
        rc = -ENOMEM;
        goto out;
    }
    rc = hostcore_copy_vector(uargv, arg_ptrs, HOST_EXEC_MAX_ARGC,
                              arg_store, HOST_EXEC_ARG_BUF_SIZE);
    if (rc < 0)
        goto out;
    rc = hostcore_copy_vector(uenvp, env_ptrs, HOST_EXEC_MAX_ENVC,
                              env_store, HOST_EXEC_ENV_BUF_SIZE);
    if (rc < 0)
        goto out;
    rc = ks_exec_current(dirfd, path, flags, arg_ptrs, env_ptrs, frame);
out:
    if (arg_store != NULL)
        ks_free(arg_store);
    if (arg_ptrs != NULL)
        ks_free(arg_ptrs);
    if (env_store != NULL)
        ks_free(env_store);
    if (env_ptrs != NULL)
        ks_free(env_ptrs);
    return rc;
}

void host_execve_handler(uint64_t regs[6], trap_frame_t *frame)
{
    regs[0] = (uint64_t)hostcore_exec_common(AT_FDCWD, regs[0], regs[1],
                                             regs[2], 0U, frame);
}

void host_execveat_handler(uint64_t regs[6], trap_frame_t *frame)
{
    uint64_t flags = regs[4];

    if ((flags & ~((uint64_t)AT_EMPTY_PATH | (uint64_t)AT_SYMLINK_NOFOLLOW)) != 0U) {
        regs[0] = (uint64_t)(int64_t)-EINVAL;
        return;
    }
    if (regs[1] == 0U) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    regs[0] = (uint64_t)hostcore_exec_common((int)(int32_t)regs[0], regs[1],
                                             regs[2], regs[3], flags, frame);
}
#endif

#if KS_ENABLE_PROC_CREATE
void host_clone_handler(uint64_t regs[6], trap_frame_t *frame)
{
    int64_t rc = ks_clone_current(regs[0], regs[1], regs[2], regs[3],
                                       regs[4], frame);

    regs[0] = (uint64_t)rc;
}
#endif

void proc_ids_handler(uint64_t syscall_num, uint64_t regs[6], task_t *current)
{
    (void)current;

    if (!ks_task_identity_available()) {
        host_core_enosys(regs);
        return;
    }

    switch (syscall_num) {
    case LINUX_SYS_SET_TID_ADDR:
        /*
           The host stores clear_child_tid and performs the futex wake when
           the task exits. The library only preserves the Linux return value:
           the current TID.
        */
        regs[0] = (uint64_t)ks_set_tid_address(regs[0]);
        break;
    case LINUX_SYS_GETTID:
        regs[0] = (uint64_t)ks_current_tid();
        break;
    case LINUX_SYS_GETPID:
        regs[0] = (uint64_t)ks_current_pid();
        break;
    case LINUX_SYS_GETPPID:
        regs[0] = (uint64_t)ks_current_ppid();
        break;
    case LINUX_SYS_GETUID:
        regs[0] = (uint64_t)ks_current_uid();
        break;
    case LINUX_SYS_GETEUID:
        regs[0] = (uint64_t)ks_current_euid();
        break;
    case LINUX_SYS_GETGID:
        regs[0] = (uint64_t)ks_current_gid();
        break;
    case LINUX_SYS_GETEGID:
        regs[0] = (uint64_t)ks_current_egid();
        break;

    case LINUX_SYS_SETUID: {
        uint32_t uid = (uint32_t)regs[0];
        int rc = ks_set_current_ids(uid, uid, ks_current_gid(),
                                    ks_current_egid());
        regs[0] = rc < 0 ? (uint64_t)(int64_t)rc : 0;
        break;
    }

    case LINUX_SYS_SETGID: {
        uint32_t gid = (uint32_t)regs[0];
        int rc = ks_set_current_ids(ks_current_uid(), ks_current_euid(),
                                    gid, gid);
        regs[0] = rc < 0 ? (uint64_t)(int64_t)rc : 0;
        break;
    }

    case LINUX_SYS_SETRESUID: {
        uint32_t uid = ks_current_uid();
        uint32_t euid = ks_current_euid();
        int rc;

        if ((uint32_t)regs[0] != UINT32_MAX)
            uid = (uint32_t)regs[0];
        if ((uint32_t)regs[1] != UINT32_MAX)
            euid = (uint32_t)regs[1];
        rc = ks_set_current_ids(uid, euid, ks_current_gid(),
                                ks_current_egid());
        regs[0] = rc < 0 ? (uint64_t)(int64_t)rc : 0;
        break;
    }

    case LINUX_SYS_GETRESUID: {
        uint32_t uid = ks_current_uid();
        uint32_t euid = ks_current_euid();
        uint32_t suid = euid;

        if (regs[0] == 0U || regs[1] == 0U || regs[2] == 0U) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            break;
        }
        if (copy_to_user_bytes(&uid, (void *)(uintptr_t)regs[0], sizeof(uid)) < 0 ||
            copy_to_user_bytes(&euid, (void *)(uintptr_t)regs[1], sizeof(euid)) < 0 ||
            copy_to_user_bytes(&suid, (void *)(uintptr_t)regs[2], sizeof(suid)) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            break;
        }
        regs[0] = 0;
        break;
    }

    case LINUX_SYS_SETRESGID: {
        uint32_t gid = ks_current_gid();
        uint32_t egid = ks_current_egid();
        int rc;

        if ((uint32_t)regs[0] != UINT32_MAX)
            gid = (uint32_t)regs[0];
        if ((uint32_t)regs[1] != UINT32_MAX)
            egid = (uint32_t)regs[1];
        rc = ks_set_current_ids(ks_current_uid(), ks_current_euid(),
                                gid, egid);
        regs[0] = rc < 0 ? (uint64_t)(int64_t)rc : 0;
        break;
    }

    case LINUX_SYS_GETRESGID: {
        uint32_t gid = ks_current_gid();
        uint32_t egid = ks_current_egid();
        uint32_t sgid = egid;

        if (regs[0] == 0U || regs[1] == 0U || regs[2] == 0U) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            break;
        }
        if (copy_to_user_bytes(&gid, (void *)(uintptr_t)regs[0], sizeof(gid)) < 0 ||
            copy_to_user_bytes(&egid, (void *)(uintptr_t)regs[1], sizeof(egid)) < 0 ||
            copy_to_user_bytes(&sgid, (void *)(uintptr_t)regs[2], sizeof(sgid)) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            break;
        }
        regs[0] = 0;
        break;
    }

    case LINUX_SYS_SETPGID: {
        int rc = ks_setpgid((int)(int32_t)regs[0], (int)(int32_t)regs[1]);
        regs[0] = rc < 0 ? (uint64_t)(int64_t)rc : 0;
        break;
    }

    case LINUX_SYS_GETPGID: {
        uint32_t pgid = 0U;
        int rc = ks_getpgid((int)(int32_t)regs[0], &pgid);
        regs[0] = rc < 0 ? (uint64_t)(int64_t)rc : (uint64_t)pgid;
        break;
    }

    case LINUX_SYS_GETSID: {
        uint32_t sid = 0U;
        int rc = ks_getsid((int)(int32_t)regs[0], &sid);
        regs[0] = rc < 0 ? (uint64_t)(int64_t)rc : (uint64_t)sid;
        break;
    }

    case LINUX_SYS_SETSID: {
        uint32_t sid = 0U;
        int rc = ks_setsid(&sid);
        regs[0] = rc < 0 ? (uint64_t)(int64_t)rc : (uint64_t)sid;
        break;
    }

    default:
        host_core_enosys(regs);
        break;
    }
}

void sched_yield_handler(uint64_t regs[6])
{
    int rc = ks_yield_current();
    regs[0] = (rc < 0) ? (uint64_t)(int64_t)rc : 0;
}

static int hostcore_timespec_to_ns(const struct kernel_timespec *ts,
                                   uint64_t *out)
{
    if (ts->tv_sec < 0 || ts->tv_nsec < 0 ||
        ts->tv_nsec >= 1000000000LL)
        return -EINVAL;
    if ((uint64_t)ts->tv_sec >
        (UINT64_MAX - (uint64_t)ts->tv_nsec) / 1000000000ULL)
        return -EINVAL;
    *out = (uint64_t)ts->tv_sec * 1000000000ULL +
           (uint64_t)ts->tv_nsec;
    return 0;
}

static int64_t hostcore_sleep_until(uint64_t deadline, uint64_t rem_user)
{
    int64_t rc = ks_sleep_until_ns(deadline);
    uint64_t now;
    uint64_t rem;
    struct kernel_timespec ts;

    if (rc != -EINTR)
        return rc;
    if (rem_user == 0U)
        return -EINTR;
    now = ks_monotonic_ns();
    rem = deadline > now ? deadline - now : 0U;
    ts.tv_sec = (int64_t)(rem / 1000000000ULL);
    ts.tv_nsec = (int64_t)(rem % 1000000000ULL);
    if (copy_to_user_bytes(&ts, (void *)(uintptr_t)rem_user, sizeof(ts)) < 0)
        return -EFAULT;
    return -EINTR;
}

void nanosleep_handler(uint64_t regs[6])
{
    struct kernel_timespec req;
    uint64_t duration;
    uint64_t deadline;
    uint64_t now;
    int64_t rc;

    if (regs[0] == 0U) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    if (copy_from_user_bytes((const void *)(uintptr_t)regs[0], &req,
                             sizeof(req)) < 0) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    rc = hostcore_timespec_to_ns(&req, &duration);
    if (rc < 0) {
        regs[0] = (uint64_t)rc;
        return;
    }
    now = ks_monotonic_ns();
    deadline = duration > UINT64_MAX - now ? UINT64_MAX : now + duration;
    regs[0] = (uint64_t)hostcore_sleep_until(deadline, regs[1]);
}

void clock_nanosleep_handler(uint64_t regs[6])
{
    struct kernel_timespec req;
    uint64_t ns;
    uint64_t deadline;
    uint64_t now;
    uint32_t flags = (uint32_t)regs[1];
    int clockid = (int)regs[0];
    int64_t rc;

    if (clockid != 0 && clockid != 1) {
        regs[0] = (uint64_t)(int64_t)-EINVAL;
        return;
    }
    if (regs[2] == 0U) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    if (copy_from_user_bytes((const void *)(uintptr_t)regs[2], &req,
                             sizeof(req)) < 0) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    rc = hostcore_timespec_to_ns(&req, &ns);
    if (rc < 0) {
        regs[0] = (uint64_t)rc;
        return;
    }
    if ((flags & ~1U) != 0U) {
        regs[0] = (uint64_t)(int64_t)-EINVAL;
        return;
    }
    /* CLOCK_REALTIME absolute is not available from the host time port yet;
       absolute values are interpreted on the monotonic clock for now. */
    if ((flags & 1U) != 0U) {
        deadline = ns;
    } else {
        now = ks_monotonic_ns();
        deadline = ns > UINT64_MAX - now ? UINT64_MAX : now + ns;
    }
    regs[0] = (uint64_t)hostcore_sleep_until(deadline, regs[3]);
}

void futex_handler(uint64_t regs[6])
{
    int op = (int)regs[1] & ~(FUTEX_PRIVATE_FLAG | FUTEX_CLOCK_REALTIME);
    uint64_t uaddr = regs[0];
    uint32_t val = (uint32_t)regs[2];

    if (op == FUTEX_WAIT) {
        uint64_t deadline = UINT64_MAX;

        if (regs[3] != 0U) {
            struct kernel_timespec ts;
            uint64_t duration;
            uint64_t now;
            int64_t rc;

            if (copy_from_user_bytes((const void *)(uintptr_t)regs[3],
                                     &ts, sizeof(ts)) < 0) {
                regs[0] = (uint64_t)(int64_t)-EFAULT;
                return;
            }
            rc = hostcore_timespec_to_ns(&ts, &duration);
            if (rc < 0) {
                regs[0] = (uint64_t)rc;
                return;
            }
            now = ks_monotonic_ns();
            deadline = duration > UINT64_MAX - now
                           ? UINT64_MAX
                           : now + duration;
        }
        regs[0] = (uint64_t)(int64_t)ks_futex_wait(uaddr, val,
                                                            deadline);
        return;
    }
    if (op == FUTEX_WAKE) {
        regs[0] = (uint64_t)(int64_t)ks_futex_wake(uaddr,
                                                            (int)regs[2]);
        return;
    }
    if (op == 6 || op == 7 || op == 8) { /* FUTEX_LOCK/UNLOCK/TRYLOCK_PI */
        regs[0] = (uint64_t)(int64_t)-ENOTSUP;
        return;
    }
    regs[0] = (uint64_t)(int64_t)-ENOSYS;
}

#if ARCH_X86_64
#define HOST_SIGACTION_ABI_SIZE 32U
#else
#define HOST_SIGACTION_ABI_SIZE 32U
#endif

static bool hostcore_signal_ignored_by_default(int sig)
{
    switch (sig) {
    case SIGCHLD:
    case SIGCONT:
    case SIGURG:
    case SIGWINCH:
    case SIGTTIN:
    case SIGTTOU:
    case SIGTSTP:
        return true;
    default:
        return false;
    }
}

void deliver_pending_signals(task_t *t, trap_frame_t *frame)
{
    struct ks_host_signal_state *state = ks_signal_state();
    uint64_t unblocked;
    uint64_t bit;
    uint64_t current_mask;
    uint32_t current_tid;
    uint64_t restorer;
    uint64_t sa_mask;
    int sig;
    struct ks_host_sigaction *action;

    (void)t;
    if (state == NULL || frame == NULL)
        return;
    if (state->frame_sp != 0U)
        return; /* only one user sigframe; defer further signals */
    current_mask = ks_signal_mask_get();
    unblocked = state->pending & ~current_mask;
    if (unblocked == 0U)
        return;
    current_tid = ks_current_tid();
    sig = 0;
    for (int i = 0; i < (int)KS_NSIG; i++) {
        if ((unblocked & (1ULL << (uint32_t)i)) == 0U)
            continue;
        if (state->pending_tid[i] != 0U &&
            state->pending_tid[i] != (uint64_t)current_tid)
            continue;
        sig = i + 1;
        break;
    }
    if (sig == 0)
        return;
    bit = 1ULL << (uint32_t)(sig - 1);
    state->pending &= ~bit;
    state->pending_tid[sig - 1] = 0U;
    action = &state->actions[sig - 1];

    if (action->handler == SIG_IGN)
        return;
    if (action->handler == SIG_DFL) {
        if (hostcore_signal_ignored_by_default(sig))
            return;
        ks_exit_current_signal(sig);
        return;
    }

    ks_signal_saved_mask_set(current_mask);
    restorer = action->restorer;
#if ARCH_X86_64
    if (restorer == 0U)
        restorer = ks_sigret_page();
    if (restorer == 0U)
        goto fail;
#endif

    sa_mask = action->mask &
              ~((1ULL << (SIGKILL - 1)) | (1ULL << (SIGSTOP - 1)));
    ks_signal_mask_set(current_mask | bit | sa_mask);

#if ARCH_X86_64
    {
        trap_frame_t saved = *frame;
        uint64_t usp = frame->rsp & ~15ULL;
        uint64_t frame_addr;
        uint64_t ret_addr = restorer;

        if ((action->flags & KS_SA_RESTART) != 0U &&
            (int64_t)frame->rax == -EINTR &&
            state->restart_rip != 0U) {
            saved.rip = state->restart_rip;
            saved.rax = state->restart_syscall_nr;
        }
        usp -= sizeof(trap_frame_t);
        if (copy_to_user_bytes(&saved, (void *)(uintptr_t)usp,
                               sizeof(saved)) < 0)
            goto fail;
        frame_addr = usp;
        usp -= sizeof(ret_addr);
        if (copy_to_user_bytes(&ret_addr, (void *)(uintptr_t)usp,
                               sizeof(ret_addr)) < 0)
            goto fail;
        state->frame_sp = frame_addr;
        frame->rsp = usp;
        frame->rip = action->handler;
        frame->rdi = (uint64_t)(uint32_t)sig;
        frame->rflags &= ~(1ULL << 10);
    }
#elif ARCH_AARCH64
    {
        uint64_t usp = ks_abi_user_sp(frame) & ~15ULL;

        /*
           No SA_RESTORER: place a tiny rt_sigreturn trampoline on the user
           stack. Reserve 16 bytes so the handler stack stays 16-byte aligned
           (the trampoline itself is 8 bytes).
        */
        if (restorer == 0U) {
            uint32_t tramp[2];

            tramp[0] = 0xd2801168U; /* mov x8, #139 */
            tramp[1] = 0xd4000001U; /* svc #0 */
            usp -= 16U;
            if (copy_to_user_bytes(tramp, (void *)(uintptr_t)usp,
                                   sizeof(tramp)) < 0)
                goto fail;
            restorer = usp;
        }
        usp -= sizeof(trap_frame_t);
        if (copy_to_user_bytes(frame, (void *)(uintptr_t)usp,
                               sizeof(trap_frame_t)) < 0)
            goto fail;
        state->frame_sp = usp;
        frame->usp = usp;
        frame->r[0] = (uint64_t)(uint32_t)sig; /* x0 = signum */
        frame->r[30] = restorer;               /* lr = restorer */
        frame->elr = action->handler;
    }
#else
    (void)frame;
    (void)restorer;
    goto fail;
#endif
    return;

fail:
    state->pending |= bit;
    ks_signal_mask_set(current_mask);
}

void signal_deliver_from_trap(void *frame_ptr)
{
#if ARCH_X86_64
    trap_frame_t *frame = (trap_frame_t *)frame_ptr;

    if (frame == NULL || !ks_current_is_user_process())
        return;
    if ((frame->cs & 3U) != 3U)
        return;
    deliver_pending_signals(NULL, frame);
#elif ARCH_AARCH64
    trap_frame_t *frame = (trap_frame_t *)frame_ptr;

    if (frame == NULL || !ks_current_is_user_process())
        return;
    if ((frame->spsr & 0xfUL) != 0U)
        return; /* EL1h/K, not a user trap frame */
    deliver_pending_signals(NULL, frame);
#else
    (void)frame_ptr;
#endif
}

void sigaction_handler(uint64_t regs[6], task_t *current)
{
    struct ks_host_signal_state *state = ks_signal_state();
    struct kernel_sigaction act;
    struct kernel_sigaction old;
    int sig = (int)regs[0];

    (void)current;
    if (state == NULL) {
        host_core_enosys(regs);
        return;
    }
    if (regs[3] != sizeof(uint64_t)) {
        regs[0] = (uint64_t)(int64_t)-EINVAL;
        return;
    }
    if (sig < 1 || sig > (int)KS_NSIG ||
        sig == SIGKILL || sig == SIGSTOP) {
        regs[0] = (uint64_t)(int64_t)-EINVAL;
        return;
    }
    memset(&act, 0, sizeof(act));
    if (regs[1] != 0U &&
        copy_from_user_bytes((const void *)(uintptr_t)regs[1], &act,
                             HOST_SIGACTION_ABI_SIZE) < 0) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    if (regs[2] != 0U) {
        memset(&old, 0, sizeof(old));
        old.sa_handler = state->actions[sig - 1].handler;
        old.sa_flags = state->actions[sig - 1].flags;
        old.sa_restorer = state->actions[sig - 1].restorer;
        old.sa_mask = state->actions[sig - 1].mask;
        if (copy_to_user_bytes(&old, (void *)(uintptr_t)regs[2],
                               HOST_SIGACTION_ABI_SIZE) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
    }
    if (regs[1] != 0U) {
        state->actions[sig - 1].handler = act.sa_handler;
        state->actions[sig - 1].flags = act.sa_flags;
        state->actions[sig - 1].restorer = act.sa_restorer;
        state->actions[sig - 1].mask = act.sa_mask;
    }
    regs[0] = 0;
}

void sigprocmask_handler(uint64_t regs[6], task_t *current)
{
    struct ks_host_signal_state *state = ks_signal_state();
    uint64_t set = 0U;
    uint64_t old;
    uint64_t current_mask;
    int how = (int)regs[0];

    (void)current;
    if (state == NULL) {
        host_core_enosys(regs);
        return;
    }
    if (regs[3] != sizeof(uint64_t)) {
        regs[0] = (uint64_t)(int64_t)-EINVAL;
        return;
    }
    current_mask = ks_signal_mask_get();
    if (regs[2] != 0U) {
        old = current_mask;
        if (copy_to_user_bytes(&old, (void *)(uintptr_t)regs[2],
                               sizeof(old)) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
    }
    if (regs[1] != 0U) {
        if (copy_from_user_bytes((const void *)(uintptr_t)regs[1], &set,
                                 sizeof(set)) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
        set &= ~((1ULL << (SIGKILL - 1)) | (1ULL << (SIGSTOP - 1)));
        if (how == SIG_BLOCK)
            current_mask |= set;
        else if (how == SIG_UNBLOCK)
            current_mask &= ~set;
        else if (how == SIG_SETMASK)
            current_mask = set;
        else {
            regs[0] = (uint64_t)(int64_t)-EINVAL;
            return;
        }
        ks_signal_mask_set(current_mask);
    }
    regs[0] = 0;
}

#define HOSTCORE_SS_ONSTACK 1
#define HOSTCORE_SS_DISABLE 2

struct hostcore_user_stack {
    uint64_t ss_sp;
    int32_t ss_flags;
    uint32_t pad;
    uint64_t ss_size;
};

void sigaltstack_handler(uint64_t regs[6], task_t *current)
{
    struct ks_host_signal_state *state = ks_signal_state();
    struct hostcore_user_stack old;
    struct hostcore_user_stack next;

    (void)current;
    if (state == NULL) {
        host_core_enosys(regs);
        return;
    }
    old.ss_sp = state->altstack_sp;
    old.ss_flags = state->altstack_size != 0U ? 0 : HOSTCORE_SS_DISABLE;
    old.pad = 0U;
    old.ss_size = state->altstack_size;

    if (regs[1] != 0U &&
        copy_to_user_bytes(&old, (void *)(uintptr_t)regs[1], sizeof(old)) < 0) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    if (regs[0] != 0U) {
        if (copy_from_user_bytes((const void *)(uintptr_t)regs[0], &next,
                                 sizeof(next)) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
        if ((next.ss_flags & HOSTCORE_SS_ONSTACK) != 0) {
            regs[0] = (uint64_t)(int64_t)-EINVAL;
            return;
        }
        if ((next.ss_flags & HOSTCORE_SS_DISABLE) != 0) {
            state->altstack_sp = 0U;
            state->altstack_size = 0U;
        } else {
            if (next.ss_sp == 0U || next.ss_size == 0U) {
                regs[0] = (uint64_t)(int64_t)-EINVAL;
                return;
            }
            state->altstack_sp = next.ss_sp;
            state->altstack_size = next.ss_size;
        }
    }
    regs[0] = 0U;
}

void sigpending_handler(uint64_t regs[6], task_t *current)
{
    struct ks_host_signal_state *state = ks_signal_state();
    uint64_t pending;

    (void)current;
    if (state == NULL) {
        host_core_enosys(regs);
        return;
    }
    if (regs[1] != sizeof(uint64_t) || regs[0] == 0U) {
        regs[0] = (uint64_t)(int64_t)((regs[1] != sizeof(uint64_t))
                                          ? -EINVAL
                                          : -EFAULT);
        return;
    }
    pending = state->pending & ks_signal_mask_get();
    for (int i = 0; i < (int)KS_NSIG; i++) {
        if (state->pending_tid[i] != 0U &&
            state->pending_tid[i] != (uint64_t)ks_current_tid())
            pending &= ~(1ULL << (uint32_t)i);
    }
    if (copy_to_user_bytes(&pending, (void *)(uintptr_t)regs[0],
                           sizeof(pending)) < 0) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    regs[0] = 0;
}

void sigreturn_handler(uint64_t regs[6], task_t *current, trap_frame_t *frame)
{
    struct ks_host_signal_state *state = ks_signal_state();
    trap_frame_t saved;

    (void)current;
    if (state == NULL || frame == NULL) {
        host_core_enosys(regs);
        return;
    }
    if (state->frame_sp == 0U) {
        regs[0] = 0;
        return;
    }
    if (copy_from_user_bytes((const void *)(uintptr_t)state->frame_sp,
                             &saved, sizeof(saved)) < 0) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    *frame = saved;
    state->frame_sp = 0U;
    ks_signal_mask_set(ks_signal_saved_mask_get());
    regs[0] = ks_abi_ret(frame);
}

void kill_handler(uint64_t regs[6], task_t *current)
{
    int pid = (int)(int32_t)regs[0];
    int sig = (int)regs[1];
    int64_t rc;

    (void)current;
    if (sig < 0 || sig > (int)KS_NSIG) {
        regs[0] = (uint64_t)(int64_t)-EINVAL;
        return;
    }
    if (sig == 0) {
        regs[0] = 0U;
        return;
    }
    rc = ks_send_signal(pid, 0, sig);
    regs[0] = (uint64_t)rc;
}

void tkill_handler(uint64_t regs[6])
{
    int tid = (int)(int32_t)regs[0];
    int sig = (int)regs[1];
    int64_t rc;

    if (sig < 0 || sig > (int)KS_NSIG) {
        regs[0] = (uint64_t)(int64_t)-EINVAL;
        return;
    }
    if (sig == 0) {
        regs[0] = 0U;
        return;
    }
    rc = ks_send_signal(0, tid, sig);
    regs[0] = (uint64_t)rc;
}

void tgkill_handler(uint64_t regs[6])
{
    int tgid = (int)(int32_t)regs[0];
    int tid = (int)(int32_t)regs[1];
    int sig = (int)regs[2];
    int64_t rc;

    if (sig < 0 || sig > (int)KS_NSIG) {
        regs[0] = (uint64_t)(int64_t)-EINVAL;
        return;
    }
    if (sig == 0) {
        regs[0] = 0U;
        return;
    }
    rc = ks_send_signal(tgid, tid, sig);
    regs[0] = (uint64_t)rc;
}

void syscall_groups_handler(uint64_t syscall_num, uint64_t regs[6],
                            task_t *task)
{
    (void)task;
    if (syscall_num == LINUX_SYS_GETGROUPS) {
        uint32_t groups[KS_TASK_GROUPS_MAX];
        uint32_t count = 0U;
        int size = (int)(int32_t)regs[0];
        int rc;

        if (size < 0) {
            regs[0] = (uint64_t)(int64_t)-EINVAL;
            return;
        }
        rc = ks_getgroups(groups, KS_TASK_GROUPS_MAX, &count);
        if (rc < 0) {
            regs[0] = (uint64_t)(int64_t)rc;
            return;
        }
        if (size == 0) {
            regs[0] = (uint64_t)count;
            return;
        }
        if ((uint32_t)size < count) {
            regs[0] = (uint64_t)(int64_t)-EINVAL;
            return;
        }
        if (count > 0U &&
            copy_to_user_bytes(groups, (void *)(uintptr_t)regs[1],
                               (uint64_t)count * sizeof(uint32_t)) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
        regs[0] = (uint64_t)count;
        return;
    }

    {
        int size = (int)(int32_t)regs[0];
        uint32_t groups[KS_TASK_GROUPS_MAX];
        int rc;

        if (size < 0 || (uint32_t)size > KS_TASK_GROUPS_MAX) {
            regs[0] = (uint64_t)(int64_t)-EINVAL;
            return;
        }
        if (ks_current_euid() != 0U) {
            regs[0] = (uint64_t)(int64_t)-EPERM;
            return;
        }
        if (size > 0 &&
            copy_from_user_bytes((const void *)(uintptr_t)regs[1], groups,
                                 (uint64_t)size * sizeof(uint32_t)) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
        rc = ks_setgroups(groups, (uint32_t)size);
        regs[0] = rc < 0 ? (uint64_t)(int64_t)rc : 0;
    }
}

#define HOST_RLIMIT_NOFILE 7
#define HOST_RLIMIT_NOFILE_HARD_MAX (1024ULL * 1024ULL)
#define HOST_PR_SET_PDEATHSIG 1
#define HOST_PR_GET_PDEATHSIG 2
#define HOST_PR_GET_DUMPABLE 3
#define HOST_PR_SET_DUMPABLE 4
#define HOST_PR_SET_NAME 15
#define HOST_PR_GET_NAME 16
#define HOST_PR_SET_NO_NEW_PRIVS 38
#define HOST_PR_GET_NO_NEW_PRIVS 39
#define HOST_TIMES_TICK_HZ 100ULL
#define HOST_TIMES_NS_PER_TICK (1000000000ULL / HOST_TIMES_TICK_HZ)

static bool hostcore_rlimit_valid(int resource)
{
    return resource >= 0 &&
           resource < (int)KS_RLIMIT_COUNT;
}

static int hostcore_rlimit_apply(struct ks_host_task_policy *policy,
                                 int resource,
                                 const struct kernel_rlimit *newlim)
{
    if (!hostcore_rlimit_valid(resource))
        return -EINVAL;
    if (newlim->rlim_cur > newlim->rlim_max)
        return -EINVAL;
    if (resource == HOST_RLIMIT_NOFILE &&
        newlim->rlim_max > HOST_RLIMIT_NOFILE_HARD_MAX)
        return -EPERM;
    if (ks_current_euid() != 0U &&
        newlim->rlim_max > policy->rlimits[resource].max)
        return -EPERM;
    policy->rlimits[resource].cur = newlim->rlim_cur;
    policy->rlimits[resource].max = newlim->rlim_max;
    return 0;
}

void syscall_rlimit_handler(uint64_t syscall_num, uint64_t regs[6],
                            task_t *task)
{
    struct ks_host_task_policy *policy = ks_task_policy();
    struct kernel_rlimit rl;

    (void)task;
    if (policy == NULL) {
        host_core_enosys(regs);
        return;
    }
    if (syscall_num == LINUX_SYS_GETRLIMIT) {
        int res = (int)(int32_t)regs[0];

        if (!hostcore_rlimit_valid(res) || regs[1] == 0U) {
            regs[0] = (uint64_t)(int64_t)(!hostcore_rlimit_valid(res)
                                              ? -EINVAL
                                              : -EFAULT);
            return;
        }
        rl.rlim_cur = policy->rlimits[res].cur;
        rl.rlim_max = policy->rlimits[res].max;
        regs[0] = copy_to_user_bytes(&rl, (void *)(uintptr_t)regs[1],
                                     sizeof(rl)) < 0
                      ? (uint64_t)(int64_t)-EFAULT
                      : 0U;
        return;
    }
    if (syscall_num == LINUX_SYS_SETRLIMIT) {
        int res = (int)(int32_t)regs[0];
        int64_t rc;

        if (!hostcore_rlimit_valid(res) || regs[1] == 0U) {
            regs[0] = (uint64_t)(int64_t)(!hostcore_rlimit_valid(res)
                                              ? -EINVAL
                                              : -EFAULT);
            return;
        }
        if (copy_from_user_bytes((const void *)(uintptr_t)regs[1], &rl,
                                 sizeof(rl)) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
        rc = hostcore_rlimit_apply(policy, res, &rl);
        regs[0] = (uint64_t)rc;
        return;
    }
    {
        int pid = (int)(int32_t)regs[0];
        int res = (int)(int32_t)regs[1];
        uint64_t newp = regs[2];
        uint64_t oldp = regs[3];
        struct ks_host_task_policy *target_policy = policy;
        int64_t rc;

        if (pid != 0 && (uint32_t)pid != ks_current_pid()) {
            uint32_t target_uid = 0U;
            uint32_t target_euid = 0U;

            target_policy = ks_task_policy_by_pid(pid, &target_uid,
                                                  &target_euid);
            if (target_policy == NULL) {
                regs[0] = (uint64_t)(int64_t)-ESRCH;
                return;
            }
            if (ks_current_euid() != 0U &&
                ks_current_euid() != target_uid &&
                ks_current_euid() != target_euid) {
                regs[0] = (uint64_t)(int64_t)-EPERM;
                return;
            }
        }
        if (!hostcore_rlimit_valid(res)) {
            regs[0] = (uint64_t)(int64_t)-EINVAL;
            return;
        }
        if (newp != 0U) {
            if (copy_from_user_bytes((const void *)(uintptr_t)newp, &rl,
                                     sizeof(rl)) < 0) {
                regs[0] = (uint64_t)(int64_t)-EFAULT;
                return;
            }
            rc = hostcore_rlimit_apply(target_policy, res, &rl);
            if (rc < 0) {
                regs[0] = (uint64_t)rc;
                return;
            }
        }
        if (oldp != 0U) {
            rl.rlim_cur = target_policy->rlimits[res].cur;
            rl.rlim_max = target_policy->rlimits[res].max;
            if (copy_to_user_bytes(&rl, (void *)(uintptr_t)oldp,
                                   sizeof(rl)) < 0) {
                regs[0] = (uint64_t)(int64_t)-EFAULT;
                return;
            }
        }
        regs[0] = 0U;
    }
}

void syscall_umask_handler(uint64_t regs[6], task_t *task)
{
    struct ks_host_task_policy *policy = ks_task_policy();
    uint32_t old;

    (void)task;
    if (policy == NULL) {
        host_core_enosys(regs);
        return;
    }
    old = policy->umask;
    policy->umask = (uint32_t)regs[0] & 0777U;
    regs[0] = old;
}

void syscall_prctl_handler(uint64_t regs[6], task_t *task)
{
    struct ks_host_task_policy *policy = ks_task_policy();
    int option = (int)(int32_t)regs[0];
    uint64_t arg2 = regs[1];

    (void)task;
    if (policy == NULL) {
        host_core_enosys(regs);
        return;
    }
    switch (option) {
    case HOST_PR_SET_PDEATHSIG:
        if ((int)(int32_t)arg2 < 0 ||
            (int)(int32_t)arg2 > (int)KS_NSIG) {
            regs[0] = (uint64_t)(int64_t)-EINVAL;
            return;
        }
        policy->pdeathsig = (uint32_t)(int32_t)arg2;
        regs[0] = 0U;
        return;
    case HOST_PR_GET_PDEATHSIG: {
        int sig = (int)policy->pdeathsig;

        if (arg2 == 0U ||
            copy_to_user_bytes(&sig, (void *)(uintptr_t)arg2,
                               sizeof(sig)) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
        regs[0] = 0U;
        return;
    }
    case HOST_PR_GET_DUMPABLE:
        regs[0] = policy->dumpable ? 1U : 0U;
        return;
    case HOST_PR_SET_DUMPABLE:
        if (arg2 > 1U) {
            regs[0] = (uint64_t)(int64_t)-EINVAL;
            return;
        }
        policy->dumpable = (uint8_t)arg2;
        regs[0] = 0U;
        return;
    case HOST_PR_SET_NAME: {
        char name[KS_TASK_NAME_LEN];

        memset(name, 0, sizeof(name));
        if (copy_string_from_user((const char *)(uintptr_t)arg2, name,
                                  (int)sizeof(name)) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
        memcpy(policy->name, name, sizeof(policy->name));
        policy->name[sizeof(policy->name) - 1U] = '\0';
        regs[0] = 0U;
        return;
    }
    case HOST_PR_GET_NAME: {
        char name[KS_TASK_NAME_LEN];

        if (arg2 == 0U) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
        memset(name, 0, sizeof(name));
        memcpy(name, policy->name, sizeof(name));
        name[sizeof(name) - 1U] = '\0';
        if (copy_to_user_bytes(name, (void *)(uintptr_t)arg2,
                               sizeof(name)) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
        regs[0] = 0U;
        return;
    }
    case HOST_PR_SET_NO_NEW_PRIVS:
        if (arg2 != 1U) {
            regs[0] = (uint64_t)(int64_t)-EINVAL;
            return;
        }
        policy->no_new_privs = 1U;
        regs[0] = 0U;
        return;
    case HOST_PR_GET_NO_NEW_PRIVS:
        regs[0] = policy->no_new_privs ? 1U : 0U;
        return;
    default:
        regs[0] = (uint64_t)(int64_t)-EINVAL;
        return;
    }
}

#define HOST_ROBUST_LIST_HEAD_SIZE 24U

void syscall_robust_list_handler(uint64_t regs[6], task_t *task)
{
    struct ks_host_task_policy *policy = ks_task_policy();

    (void)task;
    if (policy == NULL) {
        host_core_enosys(regs);
        return;
    }
    if (regs[1] != (uint64_t)HOST_ROBUST_LIST_HEAD_SIZE) {
        regs[0] = (uint64_t)(int64_t)-EINVAL;
        return;
    }
    policy->robust_list = regs[0];
    regs[0] = 0U;
}

void syscall_get_robust_list_handler(uint64_t regs[6], task_t *task)
{
    struct ks_host_task_policy *policy = ks_task_policy();
    int pid = (int)(int32_t)regs[0];

    (void)task;
    if (policy == NULL) {
        host_core_enosys(regs);
        return;
    }
    if (pid != 0 && (uint32_t)pid != ks_current_pid()) {
        regs[0] = (uint64_t)(int64_t)-ESRCH;
        return;
    }
    if (regs[1] == 0U || regs[2] == 0U) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    {
        uint64_t head = policy->robust_list;
        uint64_t len = (uint64_t)HOST_ROBUST_LIST_HEAD_SIZE;

        if (copy_to_user_bytes(&head, (void *)(uintptr_t)regs[1],
                               sizeof(head)) < 0 ||
            copy_to_user_bytes(&len, (void *)(uintptr_t)regs[2],
                               sizeof(len)) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
    }
    regs[0] = 0U;
}

void syscall_times_handler(uint64_t regs[6], task_t *task)
{
    struct ks_host_task_policy *policy = ks_task_policy();
    uint64_t now;
    uint64_t utime_ns = 0U;
    uint64_t stime_ns = 0U;
    uint64_t wall_ns;
    uint64_t utime;

    (void)task;
    if (policy == NULL) {
        host_core_enosys(regs);
        return;
    }
    now = ks_monotonic_ns();
    ks_current_cpu_times(&utime_ns, &stime_ns);
    wall_ns = now > policy->start_time_ns
                  ? now - policy->start_time_ns
                  : 0U;
    utime = wall_ns > stime_ns ? wall_ns - stime_ns : 0U;
    if (regs[0] != 0U) {
        uint64_t tms[4];

        tms[0] = utime / HOST_TIMES_NS_PER_TICK;
        tms[1] = stime_ns / HOST_TIMES_NS_PER_TICK;
        tms[2] = 0U;
        tms[3] = 0U;
        if (copy_to_user_bytes(tms, (void *)(uintptr_t)regs[0],
                               sizeof(tms)) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
    }
    regs[0] = now / HOST_TIMES_NS_PER_TICK;
}

void syscall_personality_handler(uint64_t regs[6], task_t *task)
{
    struct ks_host_task_policy *policy = ks_task_policy();
    uint32_t persona = (uint32_t)regs[0];
    uint32_t old;

    (void)task;
    if (policy == NULL) {
        host_core_enosys(regs);
        return;
    }
    old = policy->personality;
    if (persona != 0xffffffffU)
        policy->personality = persona;
    regs[0] = (uint64_t)old;
}
