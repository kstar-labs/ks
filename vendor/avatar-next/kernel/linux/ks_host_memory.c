/*
   SPDX-License-Identifier: MIT

   syscall-host memory port.

   库的用户内存访问和进程地址空间操作只通过这里调用宿主。原 native
   fs/path 与 mm/brk.c、mm/mmap.c 已移除；本文件是这些符号的唯一提供者。
*/
#include "ks_host.h"
#include "linux/syscall.h"
#include "linux/syscall_internal.h"
#include "linux/ks_config.h"

static const struct ks_host_memory_ops *g_memory_ops;

void ks_set_memory_ops(const struct ks_host_memory_ops *ops)
{
    g_memory_ops = ops;
}

uint64_t ks_total_pages(void)
{
    if (g_memory_ops != NULL && g_memory_ops->total_pages != NULL)
        return g_memory_ops->total_pages();
    return 0;
}

uint64_t ks_free_pages(void)
{
    if (g_memory_ops != NULL && g_memory_ops->free_pages != NULL)
        return g_memory_ops->free_pages();
    return 0;
}

uint64_t ks_page_size(void)
{
    if (g_memory_ops != NULL && g_memory_ops->page_size != NULL)
        return g_memory_ops->page_size();
    return 0;
}

uint64_t ks_sigret_page(void)
{
    if (g_memory_ops != NULL && g_memory_ops->sigret_page != NULL)
        return g_memory_ops->sigret_page();
    return 0;
}

void *ks_alloc(uint64_t size)
{
    if (g_memory_ops == NULL || g_memory_ops->alloc == NULL)
        return NULL;
    return g_memory_ops->alloc(size);
}

void ks_free(void *ptr)
{
    if (ptr != NULL && g_memory_ops != NULL && g_memory_ops->free != NULL)
        g_memory_ops->free(ptr);
}

int copy_string_from_user(const char *ustr, char *kbuf, int maxlen)
{
    if (g_memory_ops == NULL || g_memory_ops->copy_string_from_user == NULL)
        return -1;
    return g_memory_ops->copy_string_from_user(ustr, kbuf, maxlen);
}

int copy_string_to_user(const char *kstr, char *ubuf, int maxlen)
{
    if (g_memory_ops == NULL || g_memory_ops->copy_string_to_user == NULL)
        return -1;
    return g_memory_ops->copy_string_to_user(kstr, ubuf, maxlen);
}

int copy_from_user_bytes(const void *usrc, void *kdst, uint64_t len)
{
    if (g_memory_ops == NULL || g_memory_ops->copy_from_user == NULL)
        return -1;
    return g_memory_ops->copy_from_user(kdst, usrc, len);
}

int copy_to_user_bytes(const void *ksrc, void *udst, uint64_t len)
{
    if (g_memory_ops == NULL || g_memory_ops->copy_to_user == NULL)
        return -1;
    return g_memory_ops->copy_to_user(udst, ksrc, len);
}

bool user_range_accessible(const void *ptr, uint64_t len)
{
    if (g_memory_ops == NULL || g_memory_ops->user_range_accessible == NULL)
        return false;
    return g_memory_ops->user_range_accessible(ptr, len);
}

void *sys_brk(void *addr)
{
    if (g_memory_ops == NULL || g_memory_ops->brk == NULL)
        return (void *)(uintptr_t)(intptr_t)-ENOSYS;
    return g_memory_ops->brk(addr);
}

void *sys_sbrk(int64_t increment)
{
    if (g_memory_ops == NULL || g_memory_ops->sbrk == NULL)
        return (void *)(uintptr_t)(intptr_t)-ENOSYS;
    return g_memory_ops->sbrk(increment);
}

uint64_t sys_mmap(uint64_t addr, uint64_t len, int prot, int flags, int fd,
                  uint64_t offset)
{
    if (g_memory_ops == NULL || g_memory_ops->mmap == NULL)
        return (uint64_t)(int64_t)-ENOSYS;
    return g_memory_ops->mmap(addr, len, prot, flags, fd, offset);
}

uint64_t sys_munmap(uint64_t addr, uint64_t len)
{
    if (g_memory_ops == NULL || g_memory_ops->munmap == NULL)
        return (uint64_t)(int64_t)-ENOSYS;
    return g_memory_ops->munmap(addr, len);
}

uint64_t sys_mprotect(uint64_t addr, uint64_t len, int prot)
{
    if (g_memory_ops == NULL || g_memory_ops->mprotect == NULL)
        return (uint64_t)(int64_t)-ENOSYS;
    return g_memory_ops->mprotect(addr, len, prot);
}

uint64_t sys_mremap(uint64_t old_addr, uint64_t old_size, uint64_t new_size,
                    int flags, uint64_t new_addr)
{
    if (g_memory_ops == NULL || g_memory_ops->mremap == NULL)
        return (uint64_t)(int64_t)-ENOSYS;
    return g_memory_ops->mremap(old_addr, old_size, new_size, flags, new_addr);
}
