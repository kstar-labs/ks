/*
   SPDX-License-Identifier: MIT

   ks logging compatibility layer.

   The original fs/core modules used avatar-next's klog.h. The host-backed
   syscall library does not own a UART or a log daemon, so the active syscall
   code sends formatted messages to the host log port instead.

   KS_LOG_LEVEL follows avatar-next's LOG= levels:
       0 none, 1 error, 2 warn, 3 info (default), 4 debug, 5 trace.
   A host can override it on the compiler command line; the host log callback
   may still filter levels/modules at runtime.
*/
#ifndef KS_LOG_H
#define KS_LOG_H

#include "ktypes.h"
#include "ks_host.h"

#define KS_LOG_NONE  0
#define KS_LOG_ERROR 1
#define KS_LOG_WARN  2
#define KS_LOG_INFO  3
#define KS_LOG_DEBUG 4
#define KS_LOG_TRACE 5

#ifndef KS_LOG_LEVEL
#define KS_LOG_LEVEL KS_LOG_INFO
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

#define KS_LOG_PRINT(level, module, fmt, ...) \
    do { \
        if (KS_LOG_LEVEL >= (level)) \
            ks_log_printf((uint32_t)(level), (uint64_t)(module), fmt, ##__VA_ARGS__); \
    } while (0)

#define KS_LOG_ONCE(level, module, fmt, ...) \
    do { \
        static uint32_t _ks_once; \
        if (KS_LOG_LEVEL >= (level) && _ks_once == 0U) { \
            _ks_once = 1U; \
            ks_log_printf((uint32_t)(level), (uint64_t)(module), fmt, ##__VA_ARGS__); \
        } \
    } while (0)

#define KLOG_ERROR(fmt, ...) KS_LOG_PRINT(KS_LOG_ERROR, 0ULL, fmt, ##__VA_ARGS__)
#define KLOG_WARN(fmt, ...)  KS_LOG_PRINT(KS_LOG_WARN, 0ULL, fmt, ##__VA_ARGS__)
#define KLOG_INFO(fmt, ...)  KS_LOG_PRINT(KS_LOG_INFO, 0ULL, fmt, ##__VA_ARGS__)
#define KLOG_DEBUG(fmt, ...) KS_LOG_PRINT(KS_LOG_DEBUG, LOG_MODULE_GENERIC, fmt, ##__VA_ARGS__)
#define KLOG_TRACE(fmt, ...) KS_LOG_PRINT(KS_LOG_TRACE, LOG_MODULE_GENERIC, fmt, ##__VA_ARGS__)

#define KLOG_MODULE_DEBUG(module, fmt, ...) \
    KS_LOG_PRINT(KS_LOG_DEBUG, (module), fmt, ##__VA_ARGS__)
#define KLOG_MODULE_TRACE(module, fmt, ...) \
    KS_LOG_PRINT(KS_LOG_TRACE, (module), fmt, ##__VA_ARGS__)

#define KLOG_SYSCALL(fmt, ...) KLOG_MODULE_DEBUG(LOG_MODULE_SYSCALL, fmt, ##__VA_ARGS__)

#define KLOG_ERROR_ONCE(fmt, ...) KS_LOG_ONCE(KS_LOG_ERROR, 0ULL, fmt, ##__VA_ARGS__)
#define KLOG_WARN_ONCE(fmt, ...)  KS_LOG_ONCE(KS_LOG_WARN, 0ULL, fmt, ##__VA_ARGS__)
#define KLOG_INFO_ONCE(fmt, ...)  KS_LOG_ONCE(KS_LOG_INFO, 0ULL, fmt, ##__VA_ARGS__)

#endif /* KS_LOG_H */
