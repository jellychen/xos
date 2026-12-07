/**
 * @file backend/darwin/icmp-socket.cc
 * @brief Selects an ICMP socket on Apple platforms.
 */

#include "../posix/icmp.h"

#include <cerrno>

namespace XOS::LinkProbe::Detail {

/**
 * @brief Prefer Darwin's unprivileged ICMP socket, with a raw socket fallback.
 * @param family Native destination family.
 * @param protocol ICMP or ICMPv6 protocol number.
 * @param useErrorQueue Cleared because Darwin delivers ordinary ICMP packets.
 * @return Owned descriptor or the invalid sentinel with errno set.
 */
SocketHandle OpenIcmp(int family, int protocol, bool& useErrorQueue) noexcept {
    useErrorQueue    = false;
    const int socket = ::socket(family, SOCK_DGRAM, protocol);
    if (socket >= 0 ||
        (errno != EPROTONOSUPPORT && errno != EPROTOTYPE && errno != EACCES && errno != EPERM)) {
        return socket;
    }
    return ::socket(family, SOCK_RAW, protocol);
}

}  // namespace XOS::LinkProbe::Detail
