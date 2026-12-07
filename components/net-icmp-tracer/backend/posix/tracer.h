/**
 * @file backend/posix/tracer.h
 * @brief Shares the POSIX Echo header and the native socket entry points.
 */

#ifndef XOS_NET_ICMP_TRACER_BACKEND_POSIX_TRACER_H
#define XOS_NET_ICMP_TRACER_BACKEND_POSIX_TRACER_H

#include "../../trace-hop.h"

#include <array>
#include <cstdint>
#include <optional>

namespace XOS::NetIcmpTracer::Detail {

/**
 * @brief Eight-byte ICMP Echo header, with fields encoded in network order.
 */
using EchoHeader = std::array<std::uint8_t, 8>;

/**
 * @brief Classify an ICMP error received from an intermediate hop or the destination.
 * @param ipv6 True for ICMPv6.
 * @param type ICMP message type.
 * @param code Type-specific ICMP code.
 * @return Hop status, or empty for messages unrelated to tracing.
 */
[[nodiscard]] std::optional<HopStatus>
ClassifyReply(bool ipv6, std::uint8_t type, std::uint8_t code);

#if defined(__linux__)
/**
 * @brief Open a Linux datagram ICMP socket and enable its extended error queue.
 * @param family Native IPv4 or IPv6 address family.
 * @param protocol ICMP protocol matching the family.
 * @return Owned descriptor, or -1 if the socket or error queue is unavailable.
 */
[[nodiscard]] int OpenLinuxPingSocket(int family, int protocol);

/**
 * @brief Read a queued ICMP error and match it to the current Echo Request.
 * @param socket Open Linux datagram ping socket.
 * @param ipv6 True for ICMPv6.
 * @param request Current outgoing Echo header.
 * @param hop Output hop for a matched error and its source address.
 * @return True when the error quote matches and supplies a usable response.
 */
[[nodiscard]] bool
ReadLinuxSocketError(int socket, bool ipv6, const EchoHeader& request, TraceHop& hop);
#elif defined(__APPLE__)
/**
 * @brief Open a Darwin datagram ICMP socket that uses the raw receive format.
 * @param family Native IPv4 or IPv6 address family.
 * @param protocol ICMP protocol matching the family.
 * @return Owned descriptor, or -1 when the datagram socket is unavailable.
 */
[[nodiscard]] int OpenDarwinIcmpSocket(int family, int protocol);
#endif

}  // namespace XOS::NetIcmpTracer::Detail

#endif  // XOS_NET_ICMP_TRACER_BACKEND_POSIX_TRACER_H
