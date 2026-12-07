/**
 * @file backend/bsd/icmp-socket.cc
 * @brief Selects native raw ICMP sockets on BSD systems.
 */

#include "../posix/icmp.h"

namespace XOS::LinkProbe::Detail {

/**
 * @brief Open a BSD raw ICMP socket under the calling process's credentials.
 * @param family Native destination family.
 * @param protocol ICMP or ICMPv6 protocol number.
 * @param useErrorQueue Cleared because BSD delivers ordinary ICMP packets.
 * @return Owned descriptor or the invalid sentinel with errno set.
 */
SocketHandle OpenIcmp(int family, int protocol, bool& useErrorQueue) noexcept {
    useErrorQueue = false;
    return ::socket(family, SOCK_RAW, protocol);
}

}  // namespace XOS::LinkProbe::Detail
