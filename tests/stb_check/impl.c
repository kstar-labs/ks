/* SPDX-License-Identifier: MIT */
/*
 * Minimal freestanding host for the syscall-lab STB single-header check.
 *
 * This file is the one translation unit that defines
 * SYSCALL_LAB_IMPLEMENTATION. It provides just enough host ops to exercise
 * getpid, getuid, uname and statfs through the generated syscall_lab.h.
 */
#define SYSCALL_LAB_IMPLEMENTATION
#include "syscall_lab.h"

static uint8_t g_user_mem[4096] __attribute__((aligned(64)));

static bool check_user_range(const void *ptr, uint64_t len)
{
    uint64_t base = (uint64_t)(uintptr_t)g_user_mem;
    uint64_t addr = (uint64_t)(uintptr_t)ptr;
    uint64_t offset;

    if (len == 0U)
        return true;
    if (ptr == NULL || addr < base)
        return false;
    offset = addr - base;
    if (offset > sizeof(g_user_mem))
        return false;
    return len <= (uint64_t)sizeof(g_user_mem) - offset;
}

static int check_copy_from_user(void *kdst, const void *usrc, uint64_t len)
{
    if (!check_user_range(usrc, len))
        return -1;
    if (len != 0U)
        memcpy(kdst, usrc, (size_t)len);
    return 0;
}

static int check_copy_to_user(void *udst, const void *ksrc, uint64_t len)
{
    if (!check_user_range(udst, len))
        return -1;
    if (len != 0U)
        memcpy(udst, ksrc, (size_t)len);
    return 0;
}

static int check_copy_string_from_user(const char *usrc, char *kdst, int maxlen)
{
    int i;

    if (maxlen <= 0 || usrc == NULL)
        return -1;
    for (i = 0; i < maxlen; i++) {
        if (!check_user_range(usrc + i, 1U))
            return -1;
        kdst[i] = usrc[i];
        if (usrc[i] == '\0')
            return i + 1;
    }
    kdst[maxlen - 1] = '\0';
    return -1;
}

static int check_copy_string_to_user(const char *ksrc, char *udst, int maxlen)
{
    int i;

    if (maxlen <= 0 || ksrc == NULL || udst == NULL)
        return -1;
    for (i = 0; i < maxlen; i++) {
        if (!check_user_range(udst + i, 1U))
            return -1;
        udst[i] = ksrc[i];
        if (ksrc[i] == '\0')
            return i + 1;
    }
    udst[maxlen - 1] = '\0';
    return -1;
}

static bool check_range_accessible(const void *ptr, uint64_t len)
{
    return check_user_range(ptr, len);
}

static uint64_t check_page_size(void) { return 4096U; }

static const struct syscall_host_memory_ops check_memory_ops = {
    .copy_from_user = check_copy_from_user,
    .copy_to_user = check_copy_to_user,
    .copy_string_from_user = check_copy_string_from_user,
    .copy_string_to_user = check_copy_string_to_user,
    .user_range_accessible = check_range_accessible,
    .page_size = check_page_size,
};

static uint64_t check_monotonic_ns(void) { return 5000000000ULL; }
static uint64_t check_uptime_ms(void) { return 12345ULL; }
static uint32_t check_current_cpu(void) { return 0U; }
static uint32_t check_cpu_count(void) { return 1U; }

static const struct syscall_host_system_ops check_system_ops = {
    .monotonic_ns = check_monotonic_ns,
    .uptime_ms = check_uptime_ms,
    .current_cpu = check_current_cpu,
    .cpu_count = check_cpu_count,
};

static uint32_t check_pid(void) { return 4242U; }
static uint32_t check_tid(void) { return 4243U; }
static uint32_t check_ppid(void) { return 1U; }
static uint32_t check_uid(void) { return 1000U; }
static uint32_t check_euid(void) { return 0U; }
static uint32_t check_gid(void) { return 1000U; }
static uint32_t check_egid(void) { return 2000U; }
static bool check_is_user_process(void) { return true; }

static const struct syscall_host_task_ops check_task_ops = {
    .current_pid = check_pid,
    .current_tid = check_tid,
    .current_ppid = check_ppid,
    .current_uid = check_uid,
    .current_euid = check_euid,
    .current_gid = check_gid,
    .current_egid = check_egid,
    .current_is_user_process = check_is_user_process,
};

static int64_t check_statfs(const char *path, struct syscall_host_statfs *out)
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

static const struct syscall_host_file_ops check_file_ops = {
    .statfs = check_statfs,
};

int stb_run_smoke(void)
{
    struct kernel_utsname *uts;
    trap_frame_t frame;

    syscall_lab_set_memory_ops(&check_memory_ops);
    syscall_lab_set_system_ops(&check_system_ops);
    syscall_lab_set_task_ops(&check_task_ops);
    syscall_lab_set_file_ops(&check_file_ops);

    memset(&frame, 0, sizeof(frame));
    frame.rax = 39U; /* x86_64 getpid */
    syscall_handler(&frame);
    if (frame.rax != 4242U)
        return 1;

    memset(&frame, 0, sizeof(frame));
    frame.rax = 102U; /* x86_64 getuid */
    syscall_handler(&frame);
    if (frame.rax != 1000U)
        return 2;

    uts = (struct kernel_utsname *)(void *)g_user_mem;
    memset(uts, 0, sizeof(*uts));
    memset(&frame, 0, sizeof(frame));
    frame.rax = 63U; /* x86_64 uname */
    frame.rdi = (uint64_t)(uintptr_t)uts;
    syscall_handler(&frame);
    if (frame.rax != 0U)
        return 3;
    if (uts->sysname[0] != 'L' || uts->sysname[1] != 'i' ||
        uts->sysname[2] != 'n' || uts->sysname[3] != 'u' ||
        uts->sysname[4] != 'x')
        return 4;

    {
        char *path = (char *)(void *)(g_user_mem + 0x200U);
        struct kernel_statfs *sfs =
            (struct kernel_statfs *)(void *)(g_user_mem + 0x300U);

        path[0] = '/';
        path[1] = '\0';
        memset(sfs, 0, sizeof(*sfs));
        memset(&frame, 0, sizeof(frame));
        frame.rax = 137U; /* x86_64 statfs */
        frame.rdi = (uint64_t)(uintptr_t)path;
        frame.rsi = (uint64_t)(uintptr_t)sfs;
        syscall_handler(&frame);
        if (frame.rax != 0U)
            return 5;
        if (sfs->f_type != 0xEF53 || sfs->f_bsize != 4096)
            return 6;

        /* With no linkat host op the historical EPERM fallback must remain. */
        memset(&frame, 0, sizeof(frame));
        frame.rax = 86U; /* x86_64 link */
        frame.rdi = (uint64_t)(uintptr_t)path;
        frame.rsi = (uint64_t)(uintptr_t)sfs;
        syscall_handler(&frame);
        if ((int64_t)frame.rax != -EPERM)
            return 7;
    }

    return 0;
}
