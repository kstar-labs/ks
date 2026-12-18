/*
   SPDX-License-Identifier: MIT

   Host-backed Linux socket frontend.  Copies user buffers/addresses into
   kernel buffers and forwards the operation to the host network port.
*/
#include "linux/syscall_host_net.h"
#include "linux/syscall_internal.h"
#include "syscall_host.h"
#include "syscall_lab_string.h"

#define HOSTNET_MAX_IO 1024U
#define HOSTNET_MAX_ADDR 128U
#define HOSTNET_MAX_IOV 8U
#define HOSTNET_MSG_TRUNC 0x20U
#define HOSTNET_SOL_SOCKET 1U
#define HOSTNET_SCM_RIGHTS 1U
#define HOSTNET_MAX_FDS 4U

struct hostnet_cmsghdr {
    uint64_t len;
    int32_t level;
    int32_t type;
};
_Static_assert(sizeof(struct hostnet_cmsghdr) == 16U, "bad cmsghdr");

struct hostnet_iovec {
    uint64_t base;
    uint64_t len;
};

struct hostnet_msghdr {
    uint64_t name;
    uint32_t namelen;
    uint32_t pad0;
    uint64_t iov;
    uint64_t iovlen;
    uint64_t control;
    uint64_t controllen;
    uint32_t flags;
    uint32_t pad1;
};
_Static_assert(sizeof(struct hostnet_iovec) == 16U, "bad iovec");
_Static_assert(sizeof(struct hostnet_msghdr) == 56U, "bad msghdr");

static const struct syscall_host_net_ops *g_net_ops;

void syscall_lab_set_net_ops(const struct syscall_host_net_ops *ops)
{
    g_net_ops = ops;
}

#if SYSCALL_LAB_ENABLE_NET && !SYSCALL_LAB_ENABLE_NATIVE_NET

static bool hostnet_available(void)
{
    return g_net_ops != NULL;
}

void hostnet_socket_handler(uint64_t regs[6])
{
    int rc;

    if (!hostnet_available() || g_net_ops->socket == NULL) {
        regs[0] = (uint64_t)(int64_t)-ENOSYS;
        return;
    }
    rc = g_net_ops->socket((int)(int32_t)regs[0], (int)(int32_t)regs[1],
                           (int)(int32_t)regs[2]);
    regs[0] = (uint64_t)(int64_t)rc;
}

void hostnet_socketpair_handler(uint64_t regs[6])
{
    int fds[2] = {0, 0};
    int rc;

    if (regs[3] == 0U) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    /* Validate the writable sv array before the host allocates two fds. */
    if (copy_to_user_bytes(fds, (void *)(uintptr_t)regs[3],
                           sizeof(fds)) < 0) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    if (!hostnet_available() || g_net_ops->socketpair == NULL) {
        regs[0] = (uint64_t)(int64_t)-ENOSYS;
        return;
    }
    rc = g_net_ops->socketpair((int)(int32_t)regs[0],
                               (int)(int32_t)regs[1],
                               (int)(int32_t)regs[2], fds);
    if (rc < 0) {
        regs[0] = (uint64_t)(int64_t)rc;
        return;
    }
    if (copy_to_user_bytes(fds, (void *)(uintptr_t)regs[3],
                           sizeof(fds)) < 0) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    regs[0] = 0U;
}

static int64_t hostnet_copy_addr_in(uint64_t uaddr, uint32_t len,
                                    uint8_t *kbuf)
{
    if (uaddr == 0U || len == 0U || len > HOSTNET_MAX_ADDR)
        return -EINVAL;
    if (copy_from_user_bytes((const void *)(uintptr_t)uaddr, kbuf, len) < 0)
        return -EFAULT;
    return 0;
}

void hostnet_bind_handler(uint64_t regs[6])
{
    uint8_t addr[HOSTNET_MAX_ADDR];
    uint32_t len = (uint32_t)regs[2];
    int64_t rc;

    if (!hostnet_available() || g_net_ops->bind == NULL) {
        regs[0] = (uint64_t)(int64_t)-ENOSYS;
        return;
    }
    rc = hostnet_copy_addr_in(regs[1], len, addr);
    if (rc < 0) {
        regs[0] = (uint64_t)rc;
        return;
    }
    rc = g_net_ops->bind((int)(int32_t)regs[0], addr, len);
    regs[0] = (uint64_t)rc;
}

void hostnet_listen_handler(uint64_t regs[6])
{
    int64_t rc;

    if (!hostnet_available() || g_net_ops->listen == NULL) {
        regs[0] = (uint64_t)(int64_t)-ENOSYS;
        return;
    }
    rc = g_net_ops->listen((int)(int32_t)regs[0], (int)(int32_t)regs[1]);
    regs[0] = (uint64_t)rc;
}

void hostnet_accept_handler(uint64_t regs[6], bool accept4)
{
    uint8_t addr[HOSTNET_MAX_ADDR];
    uint32_t addrlen = 0U;
    uint32_t *ulen = (uint32_t *)(uintptr_t)regs[2];
    bool have_addr = regs[1] != 0U;
    int flags = accept4 ? (int)(int32_t)regs[3] : 0;
    int64_t rc;

    memset(addr, 0, sizeof(addr));
    if (!hostnet_available() || g_net_ops->accept == NULL) {
        regs[0] = (uint64_t)(int64_t)-ENOSYS;
        return;
    }
    if (have_addr) {
        if (ulen == NULL ||
            copy_from_user_bytes(ulen, &addrlen, sizeof(addrlen)) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
        if (addrlen > HOSTNET_MAX_ADDR) {
            regs[0] = (uint64_t)(int64_t)-EINVAL;
            return;
        }
    }
    rc = g_net_ops->accept((int)(int32_t)regs[0], have_addr ? addr : NULL,
                           have_addr ? &addrlen : NULL, flags);
    if (rc < 0) {
        regs[0] = (uint64_t)rc;
        return;
    }
    if (have_addr) {
        if (copy_to_user_bytes(addr, (void *)(uintptr_t)regs[1],
                               addrlen) < 0 ||
            copy_to_user_bytes(&addrlen, ulen, sizeof(addrlen)) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
    }
    regs[0] = (uint64_t)rc;
}

void hostnet_connect_handler(uint64_t regs[6])
{
    uint8_t addr[HOSTNET_MAX_ADDR];
    uint32_t len = (uint32_t)regs[2];
    int64_t rc;

    if (!hostnet_available() || g_net_ops->connect == NULL) {
        regs[0] = (uint64_t)(int64_t)-ENOSYS;
        return;
    }
    rc = hostnet_copy_addr_in(regs[1], len, addr);
    if (rc < 0) {
        regs[0] = (uint64_t)rc;
        return;
    }
    rc = g_net_ops->connect((int)(int32_t)regs[0], addr, len);
    regs[0] = (uint64_t)rc;
}

static void hostnet_name_handler(uint64_t regs[6], bool peer)
{
    uint8_t addr[HOSTNET_MAX_ADDR];
    uint32_t len = HOSTNET_MAX_ADDR;
    uint32_t *ulen = (uint32_t *)(uintptr_t)regs[2];
    int (*op)(int, void *, uint32_t *);
    int64_t rc;

    if (!hostnet_available()) {
        regs[0] = (uint64_t)(int64_t)-ENOSYS;
        return;
    }
    op = peer ? g_net_ops->getpeername : g_net_ops->getsockname;
    if (op == NULL) {
        regs[0] = (uint64_t)(int64_t)-ENOSYS;
        return;
    }
    if (regs[1] == 0U || ulen == NULL ||
        copy_from_user_bytes(ulen, &len, sizeof(len)) < 0) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    if (len > HOSTNET_MAX_ADDR) {
        regs[0] = (uint64_t)(int64_t)-EINVAL;
        return;
    }
    rc = op((int)(int32_t)regs[0], addr, &len);
    if (rc < 0) {
        regs[0] = (uint64_t)rc;
        return;
    }
    if (copy_to_user_bytes(addr, (void *)(uintptr_t)regs[1], len) < 0 ||
        copy_to_user_bytes(&len, ulen, sizeof(len)) < 0) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    regs[0] = 0U;
}

void hostnet_getsockname_handler(uint64_t regs[6])
{
    hostnet_name_handler(regs, false);
}

void hostnet_getpeername_handler(uint64_t regs[6])
{
    hostnet_name_handler(regs, true);
}

void hostnet_sendto_handler(uint64_t regs[6])
{
    uint8_t data[HOSTNET_MAX_IO];
    uint8_t addr[HOSTNET_MAX_ADDR];
    uint64_t len = regs[2];
    uint32_t addrlen = (uint32_t)regs[5];
    const void *addrp = NULL;
    int64_t rc;

    if (!hostnet_available() || g_net_ops->sendto == NULL) {
        regs[0] = (uint64_t)(int64_t)-ENOSYS;
        return;
    }
    if (len > HOSTNET_MAX_IO)
        len = HOSTNET_MAX_IO;
    if (len > 0U &&
        copy_from_user_bytes((const void *)(uintptr_t)regs[1], data,
                             len) < 0) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    if (regs[4] != 0U && addrlen > 0U) {
        rc = hostnet_copy_addr_in(regs[4], addrlen, addr);
        if (rc < 0) {
            regs[0] = (uint64_t)rc;
            return;
        }
        addrp = addr;
    }
    rc = g_net_ops->sendto((int)(int32_t)regs[0], data, len,
                           (int)(int32_t)regs[3], addrp, addrlen);
    regs[0] = (uint64_t)rc;
}

void hostnet_recvfrom_handler(uint64_t regs[6])
{
    uint8_t data[HOSTNET_MAX_IO];
    uint8_t addr[HOSTNET_MAX_ADDR];
    uint64_t len = regs[2];
    uint32_t addrlen = 0U;
    uint32_t *ulen = (uint32_t *)(uintptr_t)regs[5];
    bool have_addr = regs[4] != 0U;
    int64_t rc;

    if (!hostnet_available() || g_net_ops->recvfrom == NULL) {
        regs[0] = (uint64_t)(int64_t)-ENOSYS;
        return;
    }
    if (len > HOSTNET_MAX_IO)
        len = HOSTNET_MAX_IO;
    if (have_addr) {
        if (ulen == NULL ||
            copy_from_user_bytes(ulen, &addrlen, sizeof(addrlen)) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
        if (addrlen > HOSTNET_MAX_ADDR) {
            regs[0] = (uint64_t)(int64_t)-EINVAL;
            return;
        }
    }
    rc = g_net_ops->recvfrom((int)(int32_t)regs[0], data, len,
                             (int)(int32_t)regs[3],
                             have_addr ? addr : NULL,
                             have_addr ? &addrlen : NULL);
    if (rc < 0) {
        regs[0] = (uint64_t)rc;
        return;
    }
    {
        uint32_t copy_len = (uint32_t)rc;

        if ((uint64_t)copy_len > len)
            copy_len = (uint32_t)len;
        if (copy_to_user_bytes(data, (void *)(uintptr_t)regs[1],
                               copy_len) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
    }
    if (have_addr &&
        (copy_to_user_bytes(addr, (void *)(uintptr_t)regs[4], addrlen) < 0 ||
         copy_to_user_bytes(&addrlen, ulen, sizeof(addrlen)) < 0)) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    regs[0] = (uint64_t)rc;
}

void hostnet_setsockopt_handler(uint64_t regs[6])
{
    uint8_t optval[256];
    uint32_t optlen = (uint32_t)regs[4];
    int64_t rc;

    if (!hostnet_available() || g_net_ops->setsockopt == NULL) {
        regs[0] = (uint64_t)(int64_t)-ENOSYS;
        return;
    }
    if (optlen > sizeof(optval)) {
        regs[0] = (uint64_t)(int64_t)-EINVAL;
        return;
    }
    if (optlen > 0U &&
        copy_from_user_bytes((const void *)(uintptr_t)regs[3], optval,
                             optlen) < 0) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    rc = g_net_ops->setsockopt((int)(int32_t)regs[0],
                               (int)(int32_t)regs[1],
                               (int)(int32_t)regs[2], optval, optlen);
    regs[0] = (uint64_t)rc;
}

void hostnet_getsockopt_handler(uint64_t regs[6])
{
    uint8_t optval[256];
    uint32_t optlen = 0U;
    uint32_t *ulen = (uint32_t *)(uintptr_t)regs[4];
    int64_t rc;

    if (!hostnet_available() || g_net_ops->getsockopt == NULL) {
        regs[0] = (uint64_t)(int64_t)-ENOSYS;
        return;
    }
    if (regs[3] == 0U || ulen == NULL ||
        copy_from_user_bytes(ulen, &optlen, sizeof(optlen)) < 0) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    if (optlen > sizeof(optval)) {
        regs[0] = (uint64_t)(int64_t)-EINVAL;
        return;
    }
    rc = g_net_ops->getsockopt((int)(int32_t)regs[0],
                               (int)(int32_t)regs[1],
                               (int)(int32_t)regs[2], optval, &optlen);
    if (rc < 0) {
        regs[0] = (uint64_t)rc;
        return;
    }
    if (copy_to_user_bytes(optval, (void *)(uintptr_t)regs[3], optlen) < 0 ||
        copy_to_user_bytes(&optlen, ulen, sizeof(optlen)) < 0) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    regs[0] = 0U;
}

void hostnet_shutdown_handler(uint64_t regs[6])
{
    int64_t rc;

    if (!hostnet_available() || g_net_ops->shutdown == NULL) {
        regs[0] = (uint64_t)(int64_t)-ENOSYS;
        return;
    }
    rc = g_net_ops->shutdown((int)(int32_t)regs[0],
                             (int)(int32_t)regs[1]);
    regs[0] = (uint64_t)rc;
}

static int64_t hostnet_parse_rights(const struct hostnet_msghdr *msg,
                                   int *fds, uint32_t *nfds)
{
    struct hostnet_cmsghdr cmsg;
    uint8_t control[64];
    uint64_t copy_len;
    uint32_t count;

    if (msg->control == 0U || msg->controllen == 0U) {
        *nfds = 0U;
        return 0;
    }
    if (msg->controllen < sizeof(cmsg))
        return -EINVAL;
    copy_len = msg->controllen;
    if (copy_len > sizeof(control))
        copy_len = sizeof(control);
    if (copy_from_user_bytes((const void *)(uintptr_t)msg->control,
                             control, copy_len) < 0)
        return -EFAULT;
    memcpy(&cmsg, control, sizeof(cmsg));
    if (cmsg.len < sizeof(cmsg) || cmsg.len > copy_len)
        return -EINVAL;
    if (cmsg.level != (int32_t)HOSTNET_SOL_SOCKET ||
        cmsg.type != (int32_t)HOSTNET_SCM_RIGHTS)
        return -ENOSYS;
    count = (uint32_t)((cmsg.len - sizeof(cmsg)) / sizeof(int));
    if (count == 0U || count > HOSTNET_MAX_FDS)
        return -EINVAL;
    for (uint32_t i = 0U; i < count; i++)
        memcpy(&fds[i], control + sizeof(cmsg) + (size_t)i * sizeof(int),
               sizeof(int));
    *nfds = count;
    return 0;
}

static int64_t hostnet_write_rights(uint64_t user_control, uint64_t user_cap,
                                    const int *fds, uint32_t nfds,
                                    uint64_t *out_len)
{
    uint8_t control[64];
    struct hostnet_cmsghdr cmsg;
    uint64_t len;

    if (nfds == 0U) {
        *out_len = 0U;
        return 0;
    }
    len = sizeof(cmsg) + (uint64_t)nfds * sizeof(int);
    if (len > sizeof(control) || user_control == 0U || user_cap < len)
        return -EINVAL;
    memset(control, 0, (size_t)len);
    cmsg.len = len;
    cmsg.level = (int32_t)HOSTNET_SOL_SOCKET;
    cmsg.type = (int32_t)HOSTNET_SCM_RIGHTS;
    memcpy(control, &cmsg, sizeof(cmsg));
    memcpy(control + sizeof(cmsg), fds, nfds * sizeof(int));
    if (copy_to_user_bytes(control, (void *)(uintptr_t)user_control,
                           (uint32_t)len) < 0)
        return -EFAULT;
    *out_len = len;
    return 0;
}

void hostnet_sendmsg_handler(uint64_t regs[6])
{
    struct hostnet_msghdr msg;
    struct hostnet_iovec iov[HOSTNET_MAX_IOV];
    uint8_t data[HOSTNET_MAX_IO];
    uint8_t addr[HOSTNET_MAX_ADDR];
    uint32_t namelen = 0U;
    uint64_t total = 0U;
    int fds[HOSTNET_MAX_FDS];
    uint32_t nfds = 0U;
    int64_t rc;

    if (!hostnet_available() || g_net_ops->sendto == NULL) {
        regs[0] = (uint64_t)(int64_t)-ENOSYS;
        return;
    }
    if (regs[1] == 0U ||
        copy_from_user_bytes((const void *)(uintptr_t)regs[1], &msg,
                             sizeof(msg)) < 0) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    if (msg.iovlen > HOSTNET_MAX_IOV ||
        (msg.iovlen > 0U && msg.iov == 0U)) {
        regs[0] = (uint64_t)(int64_t)(msg.iovlen > HOSTNET_MAX_IOV
                                          ? -EINVAL
                                          : -EFAULT);
        return;
    }
    if (msg.iovlen > 0U &&
        copy_from_user_bytes((const void *)(uintptr_t)msg.iov, iov,
                             (uint64_t)msg.iovlen *
                                 sizeof(struct hostnet_iovec)) < 0) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    if (msg.name != 0U && msg.namelen > 0U) {
        if (msg.namelen > HOSTNET_MAX_ADDR) {
            regs[0] = (uint64_t)(int64_t)-EINVAL;
            return;
        }
        if (copy_from_user_bytes((const void *)(uintptr_t)msg.name, addr,
                                 msg.namelen) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
        namelen = msg.namelen;
    }
    rc = hostnet_parse_rights(&msg, fds, &nfds);
    if (rc < 0) {
        regs[0] = (uint64_t)rc;
        return;
    }
    for (uint64_t i = 0U; i < msg.iovlen; i++) {
        uint64_t take = iov[i].len;

        if (take == 0U)
            continue;
        if (iov[i].base == 0U ||
            copy_from_user_bytes((const void *)(uintptr_t)iov[i].base,
                                 data + total,
                                 take > HOSTNET_MAX_IO - total
                                     ? HOSTNET_MAX_IO - total
                                     : take) < 0) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
        if (take > HOSTNET_MAX_IO - total)
            take = HOSTNET_MAX_IO - total;
        total += take;
        if (total == HOSTNET_MAX_IO)
            break;
    }
    if (nfds > 0U) {
        if (msg.name != 0U || g_net_ops->send_fds == NULL) {
            regs[0] = (uint64_t)(int64_t)-ENOSYS;
            return;
        }
        rc = g_net_ops->send_fds((int)(int32_t)regs[0], data, total,
                                 (int)(int32_t)regs[2], fds, nfds);
    } else {
        rc = g_net_ops->sendto((int)(int32_t)regs[0], data, total,
                               (int)(int32_t)regs[2],
                               namelen > 0U ? addr : NULL, namelen);
    }
    regs[0] = (uint64_t)rc;
}

void hostnet_recvmsg_handler(uint64_t regs[6])
{
    struct hostnet_msghdr msg;
    struct hostnet_msghdr out;
    struct hostnet_iovec iov[HOSTNET_MAX_IOV];
    uint8_t data[HOSTNET_MAX_IO];
    uint8_t addr[HOSTNET_MAX_ADDR];
    uint32_t namelen = 0U;
    uint64_t total = 0U;
    uint64_t done = 0U;
    uint64_t control_len = 0U;
    int recv_fds[HOSTNET_MAX_FDS];
    uint32_t nfds = 0U;
    bool have_control;
    int64_t rc;

    if (!hostnet_available() || g_net_ops->recvfrom == NULL) {
        regs[0] = (uint64_t)(int64_t)-ENOSYS;
        return;
    }
    if (regs[1] == 0U ||
        copy_from_user_bytes((const void *)(uintptr_t)regs[1], &msg,
                             sizeof(msg)) < 0) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    have_control = msg.control != 0U && msg.controllen != 0U;
    if (msg.iovlen > HOSTNET_MAX_IOV ||
        (msg.iovlen > 0U && msg.iov == 0U)) {
        regs[0] = (uint64_t)(int64_t)(msg.iovlen > HOSTNET_MAX_IOV
                                          ? -EINVAL
                                          : -EFAULT);
        return;
    }
    if (msg.iovlen > 0U &&
        copy_from_user_bytes((const void *)(uintptr_t)msg.iov, iov,
                             (uint64_t)msg.iovlen *
                                 sizeof(struct hostnet_iovec)) < 0) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    if (msg.name != 0U) {
        if (msg.namelen > HOSTNET_MAX_ADDR) {
            regs[0] = (uint64_t)(int64_t)-EINVAL;
            return;
        }
        namelen = msg.namelen;
    }
    for (uint64_t i = 0U; i < msg.iovlen; i++) {
        if (iov[i].len > HOSTNET_MAX_IO - total)
            total = HOSTNET_MAX_IO;
        else
            total += iov[i].len;
        if (total == HOSTNET_MAX_IO)
            break;
    }
    if (have_control) {
        if (g_net_ops->recv_fds == NULL) {
            regs[0] = (uint64_t)(int64_t)-ENOSYS;
            return;
        }
        rc = g_net_ops->recv_fds(
            (int)(int32_t)regs[0], data, total, (int)(int32_t)regs[2],
            msg.name != 0U ? addr : NULL,
            msg.name != 0U ? &namelen : NULL, recv_fds, &nfds);
    } else {
        rc = g_net_ops->recvfrom((int)(int32_t)regs[0], data, total,
                                 (int)(int32_t)regs[2],
                                 msg.name != 0U ? addr : NULL,
                                 msg.name != 0U ? &namelen : NULL);
    }
    if (rc < 0) {
        regs[0] = (uint64_t)rc;
        return;
    }
    for (uint64_t i = 0U; i < msg.iovlen && done < (uint64_t)rc; i++) {
        uint64_t chunk = iov[i].len;

        if (chunk > (uint64_t)rc - done)
            chunk = (uint64_t)rc - done;
        if (chunk > 0U &&
            (iov[i].base == 0U ||
             copy_to_user_bytes(data + done,
                                (void *)(uintptr_t)iov[i].base,
                                chunk) < 0)) {
            regs[0] = (uint64_t)(int64_t)-EFAULT;
            return;
        }
        done += chunk;
    }
    if (msg.name != 0U && namelen > 0U &&
        copy_to_user_bytes(addr, (void *)(uintptr_t)msg.name,
                           namelen) < 0) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    if (have_control) {
        int64_t crc = hostnet_write_rights(msg.control, msg.controllen,
                                           recv_fds, nfds, &control_len);

        if (crc < 0) {
            regs[0] = (uint64_t)crc;
            return;
        }
    }
    out = msg;
    out.namelen = msg.name != 0U ? namelen : 0U;
    out.controllen = have_control ? control_len : 0U;
    out.flags = (uint64_t)rc > total ? HOSTNET_MSG_TRUNC : 0U;
    if (copy_to_user_bytes(&out, (void *)(uintptr_t)regs[1],
                           sizeof(out)) < 0) {
        regs[0] = (uint64_t)(int64_t)-EFAULT;
        return;
    }
    regs[0] = (uint64_t)rc;
}

#endif /* SYSCALL_LAB_ENABLE_NET && !SYSCALL_LAB_ENABLE_NATIVE_NET */
