/*
   SPDX-License-Identifier: MIT

   syscall-lab logging compatibility layer.

   The original fs/core modules used avatar-next's klog.h. The host-backed
   syscall library does not own a UART or a log daemon, so the active syscall
   code sends formatted messages to the host log port instead.

   SYSCALL_LAB_LOG_LEVEL follows avatar-next's LOG= levels:
       0 none, 1 error, 2 warn, 3 info (default), 4 debug, 5 trace.
   A host can override it on the compiler command line; the host log callback
   may still filter levels/modules at runtime.
*/
#ifndef SYSCALL_LAB_LOG_H
#define SYSCALL_LAB_LOG_H

#include "types.h"
#include "syscall_host.h"

#define SYSCALL_LAB_LOG_NONE  0
#define SYSCALL_LAB_LOG_ERROR 1
#define SYSCALL_LAB_LOG_WARN  2
#define SYSCALL_LAB_LOG_INFO  3
#define SYSCALL_LAB_LOG_DEBUG 4
#define SYSCALL_LAB_LOG_TRACE 5

#ifndef SYSCALL_LAB_LOG_LEVEL
#define SYSCALL_LAB_LOG_LEVEL SYSCALL_LAB_LOG_INFO
#endif

/* Keep the same module bits as avatar-next/include/klog.h. */
#ifndef LOG_MODULE_INIT
#define LOG_MODULE_INIT    (1ULL << 0)
#define LOG_MODULE_TASK    (1ULL << 1)
#define LOG_MODULE_DRIVER  (1ULL << 2)
#define LOG_MODULE_UART    (1ULL << 3)
#define LOG_MODULE_TIMER   (1ULL << 4)
#define LOG_MODULE_MM      (1ULL << 5)
#define LOG_MODULE_FS      (1ULL << 6)
#define LOG_MODULE_NET     (1ULL << 7)
#define LOG_MODULE_SMP     (1ULL << 8)
#define LOG_MODULE_GIC     (1ULL << 9)
#define LOG_MODULE_GENERIC (1ULL << 10)
#define LOG_MODULE_SYSCALL (1ULL << 11)
#endif

#define SYSCALL_LAB_LOG_PRINT(level, module, fmt, ...) \
    do { \
        if (SYSCALL_LAB_LOG_LEVEL >= (level)) \
            syscall_lab_log_printf((uint32_t)(level), (uint64_t)(module), fmt, ##__VA_ARGS__); \
    } while (0)

#define SYSCALL_LAB_LOG_ONCE(level, module, fmt, ...) \
    do { \
        static uint32_t _syscall_lab_once; \
        if (SYSCALL_LAB_LOG_LEVEL >= (level) && _syscall_lab_once == 0U) { \
            _syscall_lab_once = 1U; \
            syscall_lab_log_printf((uint32_t)(level), (uint64_t)(module), fmt, ##__VA_ARGS__); \
        } \
    } while (0)

#define KLOG_ERROR(fmt, ...) SYSCALL_LAB_LOG_PRINT(SYSCALL_LAB_LOG_ERROR, 0ULL, fmt, ##__VA_ARGS__)
#define KLOG_WARN(fmt, ...)  SYSCALL_LAB_LOG_PRINT(SYSCALL_LAB_LOG_WARN, 0ULL, fmt, ##__VA_ARGS__)
#define KLOG_INFO(fmt, ...)  SYSCALL_LAB_LOG_PRINT(SYSCALL_LAB_LOG_INFO, 0ULL, fmt, ##__VA_ARGS__)
#define KLOG_DEBUG(fmt, ...) SYSCALL_LAB_LOG_PRINT(SYSCALL_LAB_LOG_DEBUG, LOG_MODULE_GENERIC, fmt, ##__VA_ARGS__)
#define KLOG_TRACE(fmt, ...) SYSCALL_LAB_LOG_PRINT(SYSCALL_LAB_LOG_TRACE, LOG_MODULE_GENERIC, fmt, ##__VA_ARGS__)

#define KLOG_MODULE_DEBUG(module, fmt, ...) \
    SYSCALL_LAB_LOG_PRINT(SYSCALL_LAB_LOG_DEBUG, (module), fmt, ##__VA_ARGS__)
#define KLOG_MODULE_TRACE(module, fmt, ...) \
    SYSCALL_LAB_LOG_PRINT(SYSCALL_LAB_LOG_TRACE, (module), fmt, ##__VA_ARGS__)

#define KLOG_SYSCALL(fmt, ...) KLOG_MODULE_DEBUG(LOG_MODULE_SYSCALL, fmt, ##__VA_ARGS__)

#define KLOG_ERROR_ONCE(fmt, ...) SYSCALL_LAB_LOG_ONCE(SYSCALL_LAB_LOG_ERROR, 0ULL, fmt, ##__VA_ARGS__)
#define KLOG_WARN_ONCE(fmt, ...)  SYSCALL_LAB_LOG_ONCE(SYSCALL_LAB_LOG_WARN, 0ULL, fmt, ##__VA_ARGS__)
#define KLOG_INFO_ONCE(fmt, ...)  SYSCALL_LAB_LOG_ONCE(SYSCALL_LAB_LOG_INFO, 0ULL, fmt, ##__VA_ARGS__)

#endif /* SYSCALL_LAB_LOG_H */
