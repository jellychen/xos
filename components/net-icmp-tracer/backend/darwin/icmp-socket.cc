/**
 * @file backend/darwin/icmp-socket.cc
 * @brief Opens Darwin datagram ICMP sockets for the POSIX probe loop.
 */

#include "../posix/tracer.h"

#include <sys/socket.h>

namespace XOS::NetIcmpTracer::Detail {

/**
 * @brief Open a Darwin datagram socket that receives ICMP replies in raw socket format.
 * @param family Native IPv4 or IPv6 address family.
 * @param protocol ICMP protocol matching the family.
 * @return Owned descriptor on success, or -1 to allow a raw socket fallback.
 */
int OpenDarwinIcmpSocket(int family, int protocol) {
    return socket(family, SOCK_DGRAM, protocol);
}

}  // namespace XOS::NetIcmpTracer::Detail
