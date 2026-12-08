/**
 * @file socket-diagnostics.cc
 * @brief Queries Linux for TCP sockets bound before connect or listen.
 */

#include "socket-diagnostics.h"

#if __has_include(<linux/inet_diag.h>) && __has_include(<linux/sock_diag.h>)

#include "common/functional/scope-exit.h"

#include <cerrno>
#include <chrono>
#include <cstring>
#include <memory>
#include <span>

#include <linux/inet_diag.h>
#include <linux/netlink.h>
#include <linux/sock_diag.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

namespace XOS::OS::Detail {
namespace {

using Clock = std::chrono::steady_clock;

/**
 * @brief Read-only diagnostic dump request with one address family and a bound-only state mask.
 */
struct DumpRequest {
    /**
     * @brief Netlink envelope followed by the kernel's TCP diagnostic request.
     */
    nlmsghdr         header_;
    inet_diag_req_v2 query_;
};

/**
 * @brief Retrieve bound-only sockets for one address family before the shared deadline.
 * @param descriptor Nonblocking netlink socket owned by the caller.
 * @param family IPv4 or IPv6.
 * @param networkPort Local port in network byte order.
 * @param deadline Deadline shared across both address families.
 * @param buffer Datagram storage reused for both address families.
 * @param inodes Set to which matching positive inodes are added.
 * @return Whether a full untruncated diagnostic reply was received.
 */
bool ReadFamily(
    int                                descriptor,
    int                                family,
    std::uint16_t                      networkPort,
    Clock::time_point                  deadline,
    std::span<char>                    buffer,
    std::unordered_set<std::uint64_t>& inodes) {
    if (Clock::now() >= deadline) {
        return false;
    }
    // The TCP_BOUND_INACTIVE pseudo-state belongs to the kernel API. Some userland headers
    // do not export it. It is bit 13 in the diagnostic state mask.
    constexpr auto kBoundInactiveMask = 1u << 13;
    DumpRequest    request{};
    request.header_.nlmsg_len     = NLMSG_LENGTH(sizeof(request.query_));
    request.header_.nlmsg_type    = SOCK_DIAG_BY_FAMILY;
    request.header_.nlmsg_flags   = NLM_F_REQUEST | NLM_F_DUMP;
    request.header_.nlmsg_seq     = static_cast<unsigned>(family);
    request.query_.sdiag_family   = static_cast<unsigned char>(family);
    request.query_.sdiag_protocol = IPPROTO_TCP;
    request.query_.idiag_states   = kBoundInactiveMask;
    request.query_.id.idiag_sport = networkPort;

    sockaddr_nl kernel{};
    kernel.nl_family = AF_NETLINK;
    const auto sent  = sendto(
        descriptor,
        &request,
        request.header_.nlmsg_len,
        0,
        reinterpret_cast<const sockaddr*>(&kernel),
        sizeof(kernel));
    if (sent != request.header_.nlmsg_len) {
        return false;
    }

    for (;;) {
        const auto remaining = deadline - Clock::now();
        if (remaining <= Clock::duration::zero()) {
            return false;
        }
        pollfd     readable{descriptor, POLLIN, 0};
        const auto timeout = std::chrono::ceil<std::chrono::milliseconds>(remaining).count();
        const auto ready   = poll(&readable, 1, static_cast<int>(timeout));
        if (ready < 0 && errno == EINTR) {
            continue;
        }
        if (ready <= 0 || !(readable.revents & POLLIN)) {
            return false;
        }

        sockaddr_nl sender{};
        socklen_t   addressSize = sizeof(sender);
        const auto  received    = recvfrom(
            descriptor,
            buffer.data(),
            buffer.size(),
            MSG_TRUNC,
            reinterpret_cast<sockaddr*>(&sender),
            &addressSize);
        if (received < 0 && (errno == EAGAIN || errno == EINTR)) {
            continue;
        }
        if (received <= 0 || static_cast<std::size_t>(received) > buffer.size() ||
            addressSize != sizeof(sender) || sender.nl_family != AF_NETLINK || sender.nl_pid != 0) {
            return false;
        }

        // Validate each envelope and copy records out of the datagram without aliasing reads.
        std::size_t cursor = 0;
        const auto  size   = static_cast<std::size_t>(received);
        while (size - cursor >= NLMSG_HDRLEN) {
            nlmsghdr header;
            std::memcpy(&header, buffer.data() + cursor, sizeof(header));
            if (header.nlmsg_len < NLMSG_HDRLEN || header.nlmsg_len > size - cursor ||
                header.nlmsg_seq != request.header_.nlmsg_seq ||
                (header.nlmsg_flags & NLM_F_DUMP_INTR)) {
                return false;
            }
            const auto* payload = buffer.data() + cursor + NLMSG_HDRLEN;
            const auto  length  = header.nlmsg_len - NLMSG_HDRLEN;
            if (header.nlmsg_type == NLMSG_DONE) {
                int status = 0;
                if (length >= sizeof(status)) {
                    std::memcpy(&status, payload, sizeof(status));
                }
                return status == 0;
            }
            if (header.nlmsg_type != SOCK_DIAG_BY_FAMILY || length < sizeof(inet_diag_msg)) {
                return false;
            }
            inet_diag_msg socket;
            std::memcpy(&socket, payload, sizeof(socket));
            if (socket.idiag_family == family && socket.id.idiag_sport == networkPort &&
                socket.idiag_inode) {
                inodes.insert(socket.idiag_inode);
            }
            const auto stride = static_cast<std::size_t>(NLMSG_ALIGN(header.nlmsg_len));
            if (stride > size - cursor) {
                return false;
            }
            cursor += stride;
        }
        if (cursor != size) {
            return false;
        }
    }
}

}  // namespace

/**
 * @brief Collect visible inodes from the read-only bound TCP dump in both IP families.
 * @param port Local port in host byte order.
 * @param inodes Matched nonzero inodes.
 * @return Whether Linux delivered both dumps before the deadline.
 */
bool ReadBoundTcpInodes(std::uint16_t port, std::unordered_set<std::uint64_t>& inodes) {
    const auto descriptor =
        socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, NETLINK_SOCK_DIAG);
    if (descriptor < 0) {
        return false;
    }
    const XOS::Common::ScopeExit closeSocket([&]() noexcept { close(descriptor); });
    constexpr auto               kBufferSize = 64 * 1024;
    const auto                   storage     = std::make_unique_for_overwrite<char[]>(kBufferSize);
    const std::span              buffer(storage.get(), kBufferSize);
    const auto                   deadline    = Clock::now() + std::chrono::milliseconds(80);
    const auto                   networkPort = htons(port);
    const auto ipv4 = ReadFamily(descriptor, AF_INET, networkPort, deadline, buffer, inodes);
    const auto ipv6 = ReadFamily(descriptor, AF_INET6, networkPort, deadline, buffer, inodes);
    return ipv4 && ipv6;
}

}  // namespace XOS::OS::Detail

#else

namespace XOS::OS::Detail {

/**
 * @brief Keep the procfs and bind fallbacks available when the Linux target lacks diag headers.
 * @return False because no diagnostic dump was read.
 */
bool ReadBoundTcpInodes(std::uint16_t, std::unordered_set<std::uint64_t>&) {
    return false;
}

}  // namespace XOS::OS::Detail

#endif
