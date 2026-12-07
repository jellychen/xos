/**
 * @file backend/linux/icmp-socket.cc
 * @brief Opens Linux datagram ping sockets and decodes their extended errors.
 */

#include "../posix/tracer.h"
#include "../../native-tracer.h"

#include <array>
#include <cstring>
#include <ctime>

#include <linux/errqueue.h>
#include <unistd.h>

namespace XOS::NetIcmpTracer::Detail {

/**
 * @brief Open a Linux ping socket and enable the extended error queue for its IP family.
 * @param family Native IPv4 or IPv6 address family.
 * @param protocol ICMP protocol matching the family.
 * @return Owned descriptor on success, or -1 to allow a raw socket fallback.
 */
int OpenLinuxPingSocket(int family, int protocol) {
    const int handle = socket(family, SOCK_DGRAM | SOCK_CLOEXEC, protocol);
    if (handle < 0) {
        return -1;
    }

    // Match the error queue options to the probe family so expired hops reach user space.
    const bool ipv6    = family == AF_INET6;
    const int  enabled = 1;
    if (setsockopt(
            handle,
            ipv6 ? IPPROTO_IPV6 : IPPROTO_IP,
            ipv6 ? IPV6_RECVERR : IP_RECVERR,
            &enabled,
            sizeof(enabled)) != 0) {
        close(handle);
        return -1;
    }
    return handle;
}

/**
 * @brief Read one Linux extended error and match the quoted Echo Request sequence.
 * @param socket Open Linux datagram ping socket.
 * @param ipv6 True for ICMPv6.
 * @param request Current Echo Request header.
 * @param hop Output hop for a matched error and its source address.
 * @return True when the error quote matches and supplies a usable response.
 */
bool ReadLinuxSocketError(int socket, bool ipv6, const EchoHeader& request, TraceHop& hop) {
    // Linux returns the quoted Echo header and attaches the router address as ancillary data.
    EchoHeader quoted{};
    iovec      bytes{quoted.data(), quoted.size()};
    alignas(cmsghdr) std::array<char, CMSG_SPACE(sizeof(sock_extended_err) + sizeof(sockaddr_in6))>
           control{};
    msghdr message{};
    message.msg_iov        = &bytes;
    message.msg_iovlen     = 1;
    message.msg_control    = control.data();
    message.msg_controllen = control.size();
    if (recvmsg(socket, &message, MSG_ERRQUEUE | MSG_DONTWAIT) <
            static_cast<ssize_t>(quoted.size()) ||
        (message.msg_flags & MSG_CTRUNC) != 0 || quoted[0] != request[0] ||
        std::memcmp(quoted.data() + 6, request.data() + 6, 2) != 0) {
        return false;
    }

    // This socket enables only the extended-error control message for its address family.
    const auto* item = CMSG_FIRSTHDR(&message);
    if (item == nullptr || item->cmsg_level != (ipv6 ? IPPROTO_IPV6 : IPPROTO_IP) ||
        item->cmsg_type != (ipv6 ? IPV6_RECVERR : IP_RECVERR) ||
        item->cmsg_len < CMSG_LEN(sizeof(sock_extended_err)) ||
        item->cmsg_len > message.msg_controllen) {
        return false;
    }

    const auto* error = reinterpret_cast<const sock_extended_err*>(CMSG_DATA(item));
    if (error->ee_origin != (ipv6 ? SO_EE_ORIGIN_ICMP6 : SO_EE_ORIGIN_ICMP)) {
        return false;
    }
    const auto status = ClassifyReply(ipv6, error->ee_type, error->ee_code);
    if (!status) {
        return false;
    }

    const auto length = ipv6 ? sizeof(sockaddr_in6) : sizeof(sockaddr_in);
    if (item->cmsg_len >= CMSG_LEN(sizeof(*error) + length)) {
        const auto* sender = reinterpret_cast<const sockaddr*>(error + 1);
        if (sender->sa_family == (ipv6 ? AF_INET6 : AF_INET)) {
            hop.address_ = FormatAddress(sender, static_cast<socklen_t>(length));
        }
    }
    hop.status_ = *status;
    return true;
}

}  // namespace XOS::NetIcmpTracer::Detail
