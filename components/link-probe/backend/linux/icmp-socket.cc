/**
 * @file backend/linux/icmp-socket.cc
 * @brief Implements Linux and Android ping sockets and their extended error queue.
 */

#include "../posix/icmp.h"

#include <array>
#include <cstring>

#include <time.h>

#include <linux/errqueue.h>
#include <netinet/icmp6.h>
#include <netinet/ip_icmp.h>
#include <unistd.h>

namespace XOS::LinkProbe::Detail {

/**
 * @brief Prefer a ping socket that reports intermediate ICMP errors without raw privileges.
 * @param family Native destination family.
 * @param protocol ICMP or ICMPv6 protocol number.
 * @param useErrorQueue Set when a ping socket and its error queue are both available.
 * @return Owned descriptor or the invalid sentinel with errno set.
 */
SocketHandle OpenIcmp(int family, int protocol, bool& useErrorQueue) noexcept {
    useErrorQueue         = false;
    const bool ipv6       = family == AF_INET6;
    const int  descriptor = ::socket(family, SOCK_DGRAM | SOCK_CLOEXEC, protocol);
    if (descriptor >= 0) {
        const int enabled = 1;
        if (setsockopt(
                descriptor,
                ipv6 ? IPPROTO_IPV6 : IPPROTO_IP,
                ipv6 ? IPV6_RECVERR : IP_RECVERR,
                &enabled,
                sizeof(enabled)) == 0) {
            useErrorQueue = true;
            return descriptor;
        }
        close(descriptor);
    }
    return ::socket(family, SOCK_RAW | SOCK_CLOEXEC, protocol);
}

/**
 * @brief Translate a queued ICMP error and recover the router's numeric address.
 * @param socket Borrowed Linux ping socket.
 * @param family Native address family.
 * @param start Transmission timestamp.
 * @return The matching extended error, or an empty result when none is available.
 */
std::optional<Sample> ReadIcmpError(SocketHandle socket, int family, Clock::time_point start) {
    // Read only ancillary data. The kernel already matched the original probe to the socket.
    alignas(cmsghdr) std::array<char, 512> control{};
    msghdr                                 message{};
    message.msg_control    = control.data();
    message.msg_controllen = control.size();

    if (recvmsg(socket, &message, MSG_ERRQUEUE | MSG_DONTWAIT) < 0 ||
        (message.msg_flags & MSG_CTRUNC) != 0) {
        return {};
    }
    const bool ipv6 = family == AF_INET6;
    for (auto* item = CMSG_FIRSTHDR(&message); item != nullptr;
         item       = CMSG_NXTHDR(&message, item)) {
        if (item->cmsg_level != (ipv6 ? IPPROTO_IPV6 : IPPROTO_IP) ||
            item->cmsg_type != (ipv6 ? IPV6_RECVERR : IP_RECVERR) ||
            item->cmsg_len < CMSG_LEN(sizeof(sock_extended_err))) {
            continue;
        }

        sock_extended_err extended{};
        std::memcpy(&extended, CMSG_DATA(item), sizeof(extended));
        if (extended.ee_origin == SO_EE_ORIGIN_LOCAL) {
            return SocketError(static_cast<int>(extended.ee_errno));
        }
        if (extended.ee_origin != (ipv6 ? SO_EE_ORIGIN_ICMP6 : SO_EE_ORIGIN_ICMP)) {
            continue;
        }

        const bool expired =
            extended.ee_type == (ipv6 ? ICMP6_TIME_EXCEEDED : ICMP_TIME_EXCEEDED) &&
            extended.ee_code == 0;
        if (!expired && extended.ee_type != (ipv6 ? ICMP6_DST_UNREACH : ICMP_DEST_UNREACH)) {
            continue;
        }

        // An extended error may omit the separate offender address.
        Address offender;
        offender.size_ = ipv6 ? sizeof(sockaddr_in6) : sizeof(sockaddr_in);
        if (item->cmsg_len >= CMSG_LEN(sizeof(extended) + offender.size_)) {
            std::memcpy(&offender.storage_, CMSG_DATA(item) + sizeof(extended), offender.size_);
        }
        return Sample{
            .status_  = expired ? Status::HOP_LIMIT : Status::UNREACHABLE,
            .address_ = offender.GetFamily() == family ? FormatAddress(offender) : std::string{},
            .rtt_     = std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start),
            .native_error_ = static_cast<int>(extended.ee_errno),
        };
    }
    return {};
}

}  // namespace XOS::LinkProbe::Detail
