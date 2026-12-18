/*
   SPDX-License-Identifier: MIT

   Minimal host-backed core handlers (Stage 4B).

   When SYSCALL_LAB_ENABLE_NATIVE_TASK is 0, kernel/linux/core is not part of
   the library. These symbols keep the syscall switch intact: identity, exit,
   yield, sleep, clone (fork and CLONE_VM threads), wait, exec, signals,
   futex WAIT/WAKE and rlimit/umask/prctl/times policy use the host task port;
   remaining Linux process policy returns -ENOSYS until it gets a host interface.

   Original implementations remain in kernel/linux/core behind
   SYSCALL_LAB_ENABLE_NATIVE_TASK.
*/
#include "linux/syscall_lab_config.h"

#if !SYSCALL_LAB_ENABLE_NATIVE_TASK
#include "linux/syscall_internal.h"
#include "linux/syscall.h"
#include "linux/signal.h"
#include "syscall_host.h"
#include "syscall_lab_string.h"

static void host_core_enosys(uint64_t regs[6])
{
    regs[0] = (uint64_t)(int64_t)-ENOSYS;
}

void sys_exit(int status)
{
    syscall_lab_exit_current(status);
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
    sys_exit((int)regs[0]);
}

void wait_handler(uint64_t regs[6], task_t *me)
{
    uint64_t utime_ns = 0;
    uint64_t stime_ns = 0;
    int exit_code = 0;
    int64_t rc;
    int wait_pid = (int)(int32_t)regs[0];
    int options = (int)regs[2];

    (void)me;
    rc = syscall_lab_wait_child(wait_pid, options, &exit_code,
                                &utime_ns, &stime_ns);
    if (rc <= 0) {
        regs[0] = (uint64_t)rc;
        return;
    }
    if (regs[1] != 0U) {
        int status = (exit_code & 0xFF) << 8;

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

#if SYSCALL_LAB_ENABLE_EXEC
#define HOST_EXEC_MAX_VEC 8U
#define HOST_EXEC_ARG_BYTES 512U
#define HOST_EXEC_ENV_BYTES 512U

static int hostcore_copy_vector(uint64_t uvec, char *out[], uint32_t max,
                                char *buf, uint32_t cap)
{
    uint32_t used = 0U;

    if (uvec == 0U) {
        out[0] = NULL;
        return 0;
    }
    for (uint32_t i = 0U; i < max; i++) {
        uint64_t up = 0U;
        int len;

        if (copy_from_user_bytes(
                (const void *)(uintptr_t)(uvec + (uint64_t)i * 8U),
                &up, sizeof(up)) < 0)
            return -EFAULT;
        if (up == 0U) {
            out[i] = NULL;
            return 0;
        }
        if (used >= cap)
            return -E2BIG;
        len = copy_string_from_user((const char *)(uintptr_t)up, buf + used,
                                    (int)(cap - used));
        if (len < 0)
            return -EFAULT;
        out[i] = buf + used;
        used += (uint32_t)len;
    }
    return -E2BIG;
}

void host_execve_handler(uint64_t regs[6], trap_frame_t *frame)
{
    char path[128];
    char argbuf[HOST_EXEC_ARG_BYTES];
    char envbuf[HOST_EXEC_ENV_BYTES];
    char *argv[HOST_EXEC_MAX_VEC + 1U];
    char *envp[HOST_EXEC_MAX_VEC + 1U];
    int64_t rc;

    if (copy_string_from_user((const char *)(uintptr_t)regs[0], path,
                              (int)sizeof(path)) < 0) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    rc = hostcore_copy_vector(regs[1], argv, HOST_EXEC_MAX_VEC, argbuf,
                              (uint32_t)sizeof(argbuf));
    if (rc < 0) {
        regs[0] = (uint64_t)rc;
        return;
    }
    rc = hostcore_copy_vector(regs[2], envp, HOST_EXEC_MAX_VEC, envbuf,
                              (uint32_t)sizeof(envbuf));
    if (rc < 0) {
        regs[0] = (uint64_t)rc;
        return;
    }
    rc = syscall_lab_exec_current(path, argv, envp, frame);
    regs[0] = (uint64_t)rc;
}
#endif /* SYSCALL_LAB_ENABLE_EXEC */

#if SYSCALL_LAB_ENABLE_PROC_CREATE
void host_clone_handler(uint64_t regs[6], trap_frame_t *frame)
{
    int64_t rc = syscall_lab_clone_current(regs[0], regs[1], frame);

    regs[0] = (uint64_t)rc;
}
#endif

void proc_ids_handler(uint64_t syscall_num, uint64_t regs[6], task_t *current)
{
    (void)current;

    if (!syscall_lab_task_identity_available()) {
        host_core_enosys(regs);
        return;
    }

    switch (syscall_num) {
    case LINUX_SYS_SET_TID_ADDR:
        /*
           Store of clear_child_tid is tied to futex/task exit; the host port
           currently only has to return the TID. Full futex wake remains a
           later task-policy port.
        */
        regs[0] = (uint64_t)syscall_lab_current_tid();
        break;
    case LINUX_SYS_GETTID:
        regs[0] = (uint64_t)syscall_lab_current_tid();
        break;
    case LINUX_SYS_GETPID:
        regs[0] = (uint64_t)syscall_lab_current_pid();
        break;
    case LINUX_SYS_GETPPID:
        regs[0] = (uint64_t)syscall_lab_current_ppid();
        break;
    case LINUX_SYS_GETUID:
        regs[0] = (uint64_t)syscall_lab_current_uid();
        break;
    case LINUX_SYS_GETEUID:
        regs[0] = (uint64_t)syscall_lab_current_euid();
        break;
    case LINUX_SYS_GETGID:
        regs[0] = (uint64_t)syscall_lab_current_gid();
        break;
    case LINUX_SYS_GETEGID:
        regs[0] = (uint64_t)syscall_lab_current_egid();
        break;
    default:
        host_core_enosys(regs);
        break;
    }
}

void sched_yield_handler(uint64_t regs[6])
{
    int rc = syscall_lab_yield_current();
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

void nanosleep_handler(uint64_t regs[6])
{
    struct kernel_timespec req;
    struct kernel_timespec rem;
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
    now = syscall_lab_monotonic_ns();
    deadline = duration > UINT64_MAX - now ? UINT64_MAX : now + duration;
    rc = syscall_lab_sleep_until_ns(deadline);
    if (rc < 0) {
        regs[0] = (uint64_t)rc;
        return;
    }
    if (regs[1] != 0U) {
        rem.tv_sec = 0;
        rem.tv_nsec = 0;
        if (copy_to_user_bytes(&rem, (void *)(uintptr_t)regs[1],
                               sizeof(rem)) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
    }
    regs[0] = 0;
}

void clock_nanosleep_handler(uint64_t regs[6])
{
    struct kernel_timespec req;
    struct kernel_timespec rem;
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
        now = syscall_lab_monotonic_ns();
        deadline = ns > UINT64_MAX - now ? UINT64_MAX : now + ns;
    }
    rc = syscall_lab_sleep_until_ns(deadline);
    if (rc < 0) {
        regs[0] = (uint64_t)rc;
        return;
    }
    if ((flags & 1U) == 0U && regs[3] != 0U) {
        rem.tv_sec = 0;
        rem.tv_nsec = 0;
        if (copy_to_user_bytes(&rem, (void *)(uintptr_t)regs[3],
                               sizeof(rem)) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
    }
    regs[0] = 0;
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
            now = syscall_lab_monotonic_ns();
            deadline = duration > UINT64_MAX - now
                           ? UINT64_MAX
                           : now + duration;
        }
        regs[0] = (uint64_t)(int64_t)syscall_lab_futex_wait(uaddr, val,
                                                            deadline);
        return;
    }
    if (op == FUTEX_WAKE) {
        regs[0] = (uint64_t)(int64_t)syscall_lab_futex_wake(uaddr,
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
    struct syscall_host_signal_state *state = syscall_lab_signal_state();
    uint64_t unblocked;
    uint64_t bit;
    uint64_t current_mask;
    uint32_t current_tid;
    uint64_t restorer;
    uint64_t sa_mask;
    int sig;
    struct syscall_host_sigaction *action;

    (void)t;
    if (state == NULL || frame == NULL)
        return;
    if (state->frame_sp != 0U)
        return; /* only one user sigframe; defer further signals */
    current_mask = syscall_lab_signal_mask_get();
    unblocked = state->pending & ~current_mask;
    if (unblocked == 0U)
        return;
    current_tid = syscall_lab_current_tid();
    sig = 0;
    for (int i = 0; i < (int)SYSCALL_LAB_NSIG; i++) {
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
        syscall_lab_exit_current(128 + sig);
        return;
    }

    syscall_lab_signal_saved_mask_set(current_mask);
    restorer = action->restorer;
    if (restorer == 0U)
        restorer = syscall_lab_sigret_page();
    if (restorer == 0U)
        goto fail;

    sa_mask = action->mask &
              ~((1ULL << (SIGKILL - 1)) | (1ULL << (SIGSTOP - 1)));
    syscall_lab_signal_mask_set(current_mask | bit | sa_mask);

#if ARCH_X86_64
    {
        trap_frame_t saved = *frame;
        uint64_t usp = frame->rsp & ~15ULL;
        uint64_t frame_addr;
        uint64_t ret_addr = restorer;

        if ((action->flags & SYSCALL_LAB_SA_RESTART) != 0U &&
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
#else
    (void)frame;
    goto fail;
#endif
    return;

fail:
    state->pending |= bit;
    syscall_lab_signal_mask_set(current_mask);
}

void signal_deliver_from_trap(void *frame_ptr)
{
    (void)frame_ptr;
}

void sigaction_handler(uint64_t regs[6], task_t *current)
{
    struct syscall_host_signal_state *state = syscall_lab_signal_state();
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
    if (sig < 1 || sig > (int)SYSCALL_LAB_NSIG ||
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
    struct syscall_host_signal_state *state = syscall_lab_signal_state();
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
    current_mask = syscall_lab_signal_mask_get();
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
        syscall_lab_signal_mask_set(current_mask);
    }
    regs[0] = 0;
}

void sigaltstack_handler(uint64_t regs[6], task_t *current)
{
    (void)current;
    host_core_enosys(regs);
}

void sigpending_handler(uint64_t regs[6], task_t *current)
{
    struct syscall_host_signal_state *state = syscall_lab_signal_state();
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
    pending = state->pending & syscall_lab_signal_mask_get();
    for (int i = 0; i < (int)SYSCALL_LAB_NSIG; i++) {
        if (state->pending_tid[i] != 0U &&
            state->pending_tid[i] != (uint64_t)syscall_lab_current_tid())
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
    struct syscall_host_signal_state *state = syscall_lab_signal_state();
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
    syscall_lab_signal_mask_set(syscall_lab_signal_saved_mask_get());
    regs[0] = frame->rax;
}

void kill_handler(uint64_t regs[6], task_t *current)
{
    int pid = (int)(int32_t)regs[0];
    int sig = (int)regs[1];
    int64_t rc;

    (void)current;
    if (sig < 0 || sig > (int)SYSCALL_LAB_NSIG) {
        regs[0] = (uint64_t)(int64_t)-EINVAL;
        return;
    }
    rc = syscall_lab_send_signal(pid, 0, sig);
    regs[0] = (uint64_t)rc;
}

void tkill_handler(uint64_t regs[6])
{
    int tid = (int)(int32_t)regs[0];
    int sig = (int)regs[1];
    int64_t rc;

    if (sig < 0 || sig > (int)SYSCALL_LAB_NSIG) {
        regs[0] = (uint64_t)(int64_t)-EINVAL;
        return;
    }
    rc = syscall_lab_send_signal(0, tid, sig);
    regs[0] = (uint64_t)rc;
}

void tgkill_handler(uint64_t regs[6])
{
    int tgid = (int)(int32_t)regs[0];
    int tid = (int)(int32_t)regs[1];
    int sig = (int)regs[2];
    int64_t rc;

    if (sig < 0 || sig > (int)SYSCALL_LAB_NSIG) {
        regs[0] = (uint64_t)(int64_t)-EINVAL;
        return;
    }
    rc = syscall_lab_send_signal(tgid, tid, sig);
    regs[0] = (uint64_t)rc;
}

void syscall_groups_handler(uint64_t syscall_num, uint64_t regs[6], task_t *task)
{
    (void)syscall_num;
    (void)task;
    host_core_enosys(regs);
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
           resource < (int)SYSCALL_LAB_RLIMIT_COUNT;
}

static int hostcore_rlimit_apply(struct syscall_host_task_policy *policy,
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
    if (syscall_lab_current_euid() != 0U &&
        newlim->rlim_max > policy->rlimits[resource].max)
        return -EPERM;
    policy->rlimits[resource].cur = newlim->rlim_cur;
    policy->rlimits[resource].max = newlim->rlim_max;
    return 0;
}

void syscall_rlimit_handler(uint64_t syscall_num, uint64_t regs[6],
                            task_t *task)
{
    struct syscall_host_task_policy *policy = syscall_lab_task_policy();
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
        int64_t rc;

        if (pid != 0 && (uint32_t)pid != syscall_lab_current_pid()) {
            regs[0] = (uint64_t)(int64_t)-ESRCH;
            return;
        }
        if (!hostcore_rlimit_valid(res)) {
            regs[0] = (uint64_t)(int64_t)-EINVAL;
            return;
        }
        if (oldp != 0U) {
            rl.rlim_cur = policy->rlimits[res].cur;
            rl.rlim_max = policy->rlimits[res].max;
            if (copy_to_user_bytes(&rl, (void *)(uintptr_t)oldp,
                                   sizeof(rl)) < 0) {
                regs[0] = (uint64_t)(int64_t)-EFAULT;
                return;
            }
        }
        if (newp != 0U) {
            if (copy_from_user_bytes((const void *)(uintptr_t)newp, &rl,
                                     sizeof(rl)) < 0) {
                regs[0] = (uint64_t)(int64_t)-EFAULT;
                return;
            }
            rc = hostcore_rlimit_apply(policy, res, &rl);
            if (rc < 0) {
                regs[0] = (uint64_t)rc;
                return;
            }
        }
        regs[0] = 0U;
    }
}

void syscall_umask_handler(uint64_t regs[6], task_t *task)
{
    struct syscall_host_task_policy *policy = syscall_lab_task_policy();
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
    struct syscall_host_task_policy *policy = syscall_lab_task_policy();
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
            (int)(int32_t)arg2 > (int)SYSCALL_LAB_NSIG) {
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
        char name[SYSCALL_LAB_TASK_NAME_LEN];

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
        char name[SYSCALL_LAB_TASK_NAME_LEN];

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

void syscall_robust_list_handler(uint64_t regs[6], task_t *task)
{
    (void)task;
    host_core_enosys(regs);
}

void syscall_get_robust_list_handler(uint64_t regs[6], task_t *task)
{
    (void)task;
    host_core_enosys(regs);
}

void syscall_times_handler(uint64_t regs[6], task_t *task)
{
    struct syscall_host_task_policy *policy = syscall_lab_task_policy();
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
    now = syscall_lab_monotonic_ns();
    syscall_lab_current_cpu_times(&utime_ns, &stime_ns);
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
    (void)task;
    host_core_enosys(regs);
}
#endif /* !SYSCALL_LAB_ENABLE_NATIVE_TASK */
