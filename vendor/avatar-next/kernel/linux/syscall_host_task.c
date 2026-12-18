/*
   SPDX-License-Identifier: MIT

   syscall-host task port (Stage 4B).

   The syscall library only needs a small current-task view for its host-backed
   core: identity, TLS base, CPU accounting, sleep, exit and yield. Signals, futex,
   process creation and the rest of avatar-next's task policy remain in the
   original kernel/linux/core tree behind SYSCALL_LAB_ENABLE_NATIVE_TASK.
*/
#include "syscall_host.h"
#include "linux/syscall_internal.h"

static const struct syscall_host_task_ops *g_task_ops;

void syscall_lab_set_task_ops(const struct syscall_host_task_ops *ops)
{
    g_task_ops = ops;
}

bool syscall_lab_task_identity_available(void)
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

bool syscall_lab_task_tls_available(void)
{
    return g_task_ops != NULL &&
           g_task_ops->current_fs_base != NULL &&
           g_task_ops->set_current_fs_base != NULL;
}

bool syscall_lab_task_cpu_times_available(void)
{
    return g_task_ops != NULL && g_task_ops->current_cpu_times != NULL;
}

uint32_t syscall_lab_current_pid(void)
{
    if (g_task_ops != NULL && g_task_ops->current_pid != NULL)
        return g_task_ops->current_pid();
    return 0;
}

uint32_t syscall_lab_current_tid(void)
{
    if (g_task_ops != NULL && g_task_ops->current_tid != NULL)
        return g_task_ops->current_tid();
    return 0;
}

uint32_t syscall_lab_current_ppid(void)
{
    if (g_task_ops != NULL && g_task_ops->current_ppid != NULL)
        return g_task_ops->current_ppid();
    return 0;
}

uint32_t syscall_lab_current_uid(void)
{
    if (g_task_ops != NULL && g_task_ops->current_uid != NULL)
        return g_task_ops->current_uid();
    return 0;
}

uint32_t syscall_lab_current_euid(void)
{
    if (g_task_ops != NULL && g_task_ops->current_euid != NULL)
        return g_task_ops->current_euid();
    return 0;
}

uint32_t syscall_lab_current_gid(void)
{
    if (g_task_ops != NULL && g_task_ops->current_gid != NULL)
        return g_task_ops->current_gid();
    return 0;
}

uint32_t syscall_lab_current_egid(void)
{
    if (g_task_ops != NULL && g_task_ops->current_egid != NULL)
        return g_task_ops->current_egid();
    return 0;
}

bool syscall_lab_current_is_user_process(void)
{
    if (g_task_ops != NULL && g_task_ops->current_is_user_process != NULL)
        return g_task_ops->current_is_user_process();
    return false;
}

uint32_t syscall_lab_process_count(void)
{
    if (g_task_ops != NULL && g_task_ops->process_count != NULL)
        return g_task_ops->process_count();
    return 0;
}

uint64_t syscall_lab_current_fs_base(void)
{
    if (g_task_ops != NULL && g_task_ops->current_fs_base != NULL)
        return g_task_ops->current_fs_base();
    return 0;
}

int syscall_lab_set_current_fs_base(uint64_t fs_base)
{
    if (g_task_ops == NULL || g_task_ops->set_current_fs_base == NULL)
        return -ENOSYS;
    return g_task_ops->set_current_fs_base(fs_base);
}

void syscall_lab_current_cpu_times(uint64_t *utime_ns, uint64_t *stime_ns)
{
    if (utime_ns != NULL)
        *utime_ns = 0;
    if (stime_ns != NULL)
        *stime_ns = 0;
    if (g_task_ops != NULL && g_task_ops->current_cpu_times != NULL)
        g_task_ops->current_cpu_times(utime_ns, stime_ns);
}

void syscall_lab_exit_current(int status)
{
    if (g_task_ops != NULL && g_task_ops->exit_current != NULL)
        g_task_ops->exit_current(status);
}

int syscall_lab_yield_current(void)
{
    if (g_task_ops == NULL || g_task_ops->yield_current == NULL)
        return -ENOSYS;
    return g_task_ops->yield_current();
}

int syscall_lab_sleep_until_ns(uint64_t deadline_ns)
{
    if (g_task_ops == NULL || g_task_ops->sleep_until_ns == NULL)
        return -ENOSYS;
    return g_task_ops->sleep_until_ns(deadline_ns);
}

int syscall_lab_clone_current(uint64_t flags, uint64_t child_stack,
                              void *frame)
{
    if (g_task_ops == NULL || g_task_ops->clone_current == NULL)
        return -ENOSYS;
    return g_task_ops->clone_current(flags, child_stack, frame);
}

int syscall_lab_wait_child(int pid, int options, int *exit_code,
                           uint64_t *utime_ns, uint64_t *stime_ns)
{
    if (g_task_ops == NULL || g_task_ops->wait_child == NULL)
        return -ENOSYS;
    return g_task_ops->wait_child(pid, options, exit_code, utime_ns,
                                  stime_ns);
}

int syscall_lab_exec_current(const char *path, char *const argv[],
                             char *const envp[], void *frame)
{
    if (g_task_ops == NULL || g_task_ops->exec_current == NULL)
        return -ENOSYS;
    return g_task_ops->exec_current(path, argv, envp, frame);
}

struct syscall_host_signal_state *syscall_lab_signal_state(void)
{
    if (g_task_ops == NULL || g_task_ops->signal_state == NULL)
        return NULL;
    return g_task_ops->signal_state();
}

int syscall_lab_send_signal(int pid, int tid, int sig)
{
    if (g_task_ops == NULL || g_task_ops->send_signal == NULL)
        return -ENOSYS;
    return g_task_ops->send_signal(pid, tid, sig);
}

int syscall_lab_futex_wait(uint64_t uaddr, uint32_t expected,
                           uint64_t deadline_ns)
{
    if (g_task_ops == NULL || g_task_ops->futex_wait == NULL)
        return -ENOSYS;
    return g_task_ops->futex_wait(uaddr, expected, deadline_ns);
}

int syscall_lab_futex_wake(uint64_t uaddr, int count)
{
    if (g_task_ops == NULL || g_task_ops->futex_wake == NULL)
        return -ENOSYS;
    return g_task_ops->futex_wake(uaddr, count);
}

struct syscall_host_task_policy *syscall_lab_task_policy(void)
{
    if (g_task_ops == NULL || g_task_ops->task_policy == NULL)
        return NULL;
    return g_task_ops->task_policy();
}

uint64_t syscall_lab_signal_mask_get(void)
{
    if (g_task_ops == NULL || g_task_ops->signal_mask_get == NULL)
        return 0U;
    return g_task_ops->signal_mask_get();
}

void syscall_lab_signal_mask_set(uint64_t mask)
{
    if (g_task_ops != NULL && g_task_ops->signal_mask_set != NULL)
        g_task_ops->signal_mask_set(mask);
}

uint64_t syscall_lab_signal_saved_mask_get(void)
{
    if (g_task_ops == NULL || g_task_ops->signal_saved_mask_get == NULL)
        return 0U;
    return g_task_ops->signal_saved_mask_get();
}

void syscall_lab_signal_saved_mask_set(uint64_t mask)
{
    if (g_task_ops != NULL && g_task_ops->signal_saved_mask_set != NULL)
        g_task_ops->signal_saved_mask_set(mask);
}
