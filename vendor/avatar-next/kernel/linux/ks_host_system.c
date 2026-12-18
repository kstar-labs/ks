/*
   SPDX-License-Identifier: MIT

   syscall-host system port.

   Stage 4A covers the system services used by the syscall library: monotonic
   time, uptime, CPU identity, syscall-latency hooks and platform reboot/shutdown.
   Task/process/signal services are a later host port.
*/
#include "ks_host.h"
#include "linux/syscall_internal.h"

static const struct ks_host_system_ops *g_system_ops;

void ks_set_system_ops(const struct ks_host_system_ops *ops)
{
    g_system_ops = ops;
}

uint64_t ks_monotonic_ns(void)
{
    if (g_system_ops != NULL && g_system_ops->monotonic_ns != NULL)
        return g_system_ops->monotonic_ns();
    return 0;
}

uint64_t ks_uptime_ms(void)
{
    if (g_system_ops != NULL && g_system_ops->uptime_ms != NULL)
        return g_system_ops->uptime_ms();
    return 0;
}

void ks_delay_ms(uint32_t ms)
{
    if (g_system_ops != NULL && g_system_ops->delay_ms != NULL)
        g_system_ops->delay_ms(ms);
}

uint32_t ks_current_cpu(void)
{
    if (g_system_ops != NULL && g_system_ops->current_cpu != NULL)
        return g_system_ops->current_cpu();
    return 0;
}

uint32_t ks_cpu_count(void)
{
    if (g_system_ops != NULL && g_system_ops->cpu_count != NULL)
        return g_system_ops->cpu_count();
    return 0;
}

void ks_syscall_latency(uint64_t duration_ns, uint32_t syscall_nr)
{
    if (g_system_ops != NULL && g_system_ops->syscall_latency != NULL)
        g_system_ops->syscall_latency(duration_ns, syscall_nr);
}

int ks_reboot(void)
{
    if (g_system_ops == NULL || g_system_ops->reboot == NULL)
        return -ENOSYS;
    return g_system_ops->reboot();
}

int ks_shutdown(void)
{
    if (g_system_ops == NULL || g_system_ops->shutdown == NULL)
        return -ENOSYS;
    return g_system_ops->shutdown();
}
