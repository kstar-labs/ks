/*
   SPDX-License-Identifier: MIT

   syscall-host task port (Stage 4B).

   The syscall library only needs a small current-task view for its host-backed
   core: identity, TLS base, CPU accounting, sleep, exit and yield. Signals, futex,
   process creation and the rest of avatar-next's task policy remain in the
   original kernel/linux/core tree behind KS_ENABLE_NATIVE_TASK.
*/
#include "ks_host.h"
#include "linux/syscall_internal.h"

static const struct ks_host_task_ops *g_task_ops;

void ks_set_task_ops(const struct ks_host_task_ops *ops)
{
    g_task_ops = ops;
}

bool ks_task_identity_available(void)
{
    return g_task_ops != NULL &&
           g_task_ops->current_pid != NULL &&
           g_task_ops->current_tid != NULL &&
           g_task_ops->current_ppid != NULL &&
           g_task_ops->current_uid != NULL &&
           g_task_ops->current_euid != NULL &&
           g_task_ops->current_gid != NULL &&
           g_task_ops->current_egid != NULL;
}

bool ks_task_tls_available(void)
{
    return g_task_ops != NULL &&
           g_task_ops->current_fs_base != NULL &&
           g_task_ops->set_current_fs_base != NULL;
}

bool ks_task_cpu_times_available(void)
{
    return g_task_ops != NULL && g_task_ops->current_cpu_times != NULL;
}

uint32_t ks_current_pid(void)
{
    if (g_task_ops != NULL && g_task_ops->current_pid != NULL)
        return g_task_ops->current_pid();
    return 0;
}

uint32_t ks_current_tid(void)
{
    if (g_task_ops != NULL && g_task_ops->current_tid != NULL)
        return g_task_ops->current_tid();
    return 0;
}

uint32_t ks_current_ppid(void)
{
    if (g_task_ops != NULL && g_task_ops->current_ppid != NULL)
        return g_task_ops->current_ppid();
    return 0;
}

uint32_t ks_current_uid(void)
{
    if (g_task_ops != NULL && g_task_ops->current_uid != NULL)
        return g_task_ops->current_uid();
    return 0;
}

uint32_t ks_current_euid(void)
{
    if (g_task_ops != NULL && g_task_ops->current_euid != NULL)
        return g_task_ops->current_euid();
    return 0;
}

uint32_t ks_current_gid(void)
{
    if (g_task_ops != NULL && g_task_ops->current_gid != NULL)
        return g_task_ops->current_gid();
    return 0;
}

uint32_t ks_current_egid(void)
{
    if (g_task_ops != NULL && g_task_ops->current_egid != NULL)
        return g_task_ops->current_egid();
    return 0;
}

int ks_set_current_ids(uint32_t uid, uint32_t euid,
                       uint32_t gid, uint32_t egid)
{
    if (g_task_ops == NULL || g_task_ops->set_current_ids == NULL)
        return -ENOSYS;
    return g_task_ops->set_current_ids(uid, euid, gid, egid);
}

int ks_setpgid(int pid, int pgid)
{
    if (g_task_ops == NULL || g_task_ops->setpgid == NULL)
        return -ENOSYS;
    return g_task_ops->setpgid(pid, pgid);
}

int ks_getpgid(int pid, uint32_t *pgid)
{
    if (g_task_ops == NULL || g_task_ops->getpgid == NULL)
        return -ENOSYS;
    return g_task_ops->getpgid(pid, pgid);
}

int ks_getsid(int pid, uint32_t *sid)
{
    if (g_task_ops == NULL || g_task_ops->getsid == NULL)
        return -ENOSYS;
    return g_task_ops->getsid(pid, sid);
}

int ks_setsid(uint32_t *sid)
{
    if (g_task_ops == NULL || g_task_ops->setsid == NULL)
        return -ENOSYS;
    return g_task_ops->setsid(sid);
}

int ks_getgroups(uint32_t *groups, uint32_t capacity, uint32_t *count)
{
    if (g_task_ops == NULL || g_task_ops->getgroups == NULL)
        return -ENOSYS;
    return g_task_ops->getgroups(groups, capacity, count);
}

int ks_setgroups(const uint32_t *groups, uint32_t count)
{
    if (g_task_ops == NULL || g_task_ops->setgroups == NULL)
        return -ENOSYS;
    return g_task_ops->setgroups(groups, count);
}

bool ks_current_is_user_process(void)
{
    if (g_task_ops != NULL && g_task_ops->current_is_user_process != NULL)
        return g_task_ops->current_is_user_process();
    return false;
}

uint32_t ks_process_count(void)
{
    if (g_task_ops != NULL && g_task_ops->process_count != NULL)
        return g_task_ops->process_count();
    return 0;
}

uint64_t ks_current_fs_base(void)
{
    if (g_task_ops != NULL && g_task_ops->current_fs_base != NULL)
        return g_task_ops->current_fs_base();
    return 0;
}

int ks_set_current_fs_base(uint64_t fs_base)
{
    if (g_task_ops == NULL || g_task_ops->set_current_fs_base == NULL)
        return -ENOSYS;
    return g_task_ops->set_current_fs_base(fs_base);
}

void ks_current_cpu_times(uint64_t *utime_ns, uint64_t *stime_ns)
{
    if (utime_ns != NULL)
        *utime_ns = 0;
    if (stime_ns != NULL)
        *stime_ns = 0;
    if (g_task_ops != NULL && g_task_ops->current_cpu_times != NULL)
        g_task_ops->current_cpu_times(utime_ns, stime_ns);
}

void ks_exit_current(int status)
{
    if (g_task_ops != NULL && g_task_ops->exit_current != NULL)
        g_task_ops->exit_current(status);
}

void ks_exit_current_signal(int sig)
{
    if (g_task_ops != NULL && g_task_ops->exit_current_signal != NULL) {
        g_task_ops->exit_current_signal(sig);
        return;
    }
    ks_exit_current(128 + sig);
}

int ks_yield_current(void)
{
    if (g_task_ops == NULL || g_task_ops->yield_current == NULL)
        return -ENOSYS;
    return g_task_ops->yield_current();
}

int ks_sleep_until_ns(uint64_t deadline_ns)
{
    if (g_task_ops == NULL || g_task_ops->sleep_until_ns == NULL)
        return -ENOSYS;
    return g_task_ops->sleep_until_ns(deadline_ns);
}

int ks_clone_current(uint64_t flags, uint64_t child_stack,
                     uint64_t parent_tidptr, uint64_t tls,
                     uint64_t child_tidptr, void *frame)
{
    if (g_task_ops == NULL || g_task_ops->clone_current == NULL)
        return -ENOSYS;
    return g_task_ops->clone_current(flags, child_stack, parent_tidptr, tls,
                                     child_tidptr, frame);
}

int ks_wait_child(int pid, int options, int *exit_code,
                  int *exit_signal, uint64_t *utime_ns,
                  uint64_t *stime_ns)
{
    if (g_task_ops == NULL || g_task_ops->wait_child == NULL)
        return -ENOSYS;
    return g_task_ops->wait_child(pid, options, exit_code, exit_signal,
                                  utime_ns, stime_ns);
}

uint32_t ks_set_tid_address(uint64_t uaddr)
{
    if (g_task_ops == NULL || g_task_ops->set_tid_address == NULL)
        return ks_current_tid();
    return g_task_ops->set_tid_address(uaddr);
}

void ks_exit_group_current(int status)
{
    if (g_task_ops != NULL && g_task_ops->exit_group_current != NULL) {
        g_task_ops->exit_group_current(status);
        for (;;) {
        }
    }
    ks_exit_current(status);
    for (;;) {
    }
}

int ks_exec_current(int dirfd, const char *path, uint64_t flags,
                    char *const argv[], char *const envp[], void *frame)
{
    if (g_task_ops == NULL || g_task_ops->exec_current == NULL)
        return -ENOSYS;
    return g_task_ops->exec_current(dirfd, path, flags, argv, envp, frame);
}

struct ks_host_signal_state *ks_signal_state(void)
{
    if (g_task_ops == NULL || g_task_ops->signal_state == NULL)
        return NULL;
    return g_task_ops->signal_state();
}

int ks_send_signal(int pid, int tid, int sig)
{
    if (g_task_ops == NULL || g_task_ops->send_signal == NULL)
        return -ENOSYS;
    return g_task_ops->send_signal(pid, tid, sig);
}

int ks_futex_wait(uint64_t uaddr, uint32_t expected,
                           uint64_t deadline_ns)
{
    if (g_task_ops == NULL || g_task_ops->futex_wait == NULL)
        return -ENOSYS;
    return g_task_ops->futex_wait(uaddr, expected, deadline_ns);
}

int ks_futex_wake(uint64_t uaddr, int count)
{
    if (g_task_ops == NULL || g_task_ops->futex_wake == NULL)
        return -ENOSYS;
    return g_task_ops->futex_wake(uaddr, count);
}

struct ks_host_task_policy *ks_task_policy(void)
{
    if (g_task_ops == NULL || g_task_ops->task_policy == NULL)
        return NULL;
    return g_task_ops->task_policy();
}

struct ks_host_task_policy *ks_task_policy_by_pid(int pid,
                                                   uint32_t *uid,
                                                   uint32_t *euid)
{
    if (g_task_ops == NULL || g_task_ops->task_policy_by_pid == NULL)
        return NULL;
    return g_task_ops->task_policy_by_pid(pid, uid, euid);
}

uint64_t ks_signal_mask_get(void)
{
    if (g_task_ops == NULL || g_task_ops->signal_mask_get == NULL)
        return 0U;
    return g_task_ops->signal_mask_get();
}

void ks_signal_mask_set(uint64_t mask)
{
    if (g_task_ops != NULL && g_task_ops->signal_mask_set != NULL)
        g_task_ops->signal_mask_set(mask);
}

uint64_t ks_signal_saved_mask_get(void)
{
    if (g_task_ops == NULL || g_task_ops->signal_saved_mask_get == NULL)
        return 0U;
    return g_task_ops->signal_saved_mask_get();
}

void ks_signal_saved_mask_set(uint64_t mask)
{
    if (g_task_ops != NULL && g_task_ops->signal_saved_mask_set != NULL)
        g_task_ops->signal_saved_mask_set(mask);
}
