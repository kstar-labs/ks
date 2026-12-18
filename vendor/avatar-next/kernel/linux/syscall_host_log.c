/*
   SPDX-License-Identifier: MIT

   syscall-host logging/console port (Stage 4C).

   The syscall library no longer owns avatar-next's klog subsystem. Active
   code calls the local compatibility macros in syscall_lab_log.h, which end up
   here and are forwarded to the host's formatter/console.
*/
#include "syscall_host.h"
#include "syscall_lab_arg.h"
#include "linux/syscall_internal.h"

static const struct syscall_host_log_ops *g_log_ops;

void syscall_lab_set_log_ops(const struct syscall_host_log_ops *ops)
{
    g_log_ops = ops;
}

void syscall_lab_log_printf(uint32_t level, uint64_t module, const char *fmt, ...)
{
    syscall_lab_va_list ap;

    if (g_log_ops == NULL || g_log_ops->vprintf == NULL || fmt == NULL)
        return;

    syscall_lab_va_start(ap, fmt);
    g_log_ops->vprintf(level, module, fmt, ap);
    syscall_lab_va_end(ap);
}

int syscall_lab_log_format(char *buf, int size, const char *fmt, ...)
{
    syscall_lab_va_list ap;
    int rc;

    if (buf == NULL || size <= 0 || fmt == NULL)
        return -1;

    if (g_log_ops == NULL || g_log_ops->vformat == NULL) {
        buf[0] = '\0';
        return -1;
    }

    syscall_lab_va_start(ap, fmt);
    rc = g_log_ops->vformat(buf, size, fmt, ap);
    syscall_lab_va_end(ap);
    return rc;
}

int syscall_lab_log_write(const char *buf, uint64_t len)
{
    if (g_log_ops == NULL || g_log_ops->write == NULL)
        return -ENOSYS;
    return g_log_ops->write(buf, len);
}
