/**
 * @file backend/posix/icmp.h
 * @brief Declares platform hooks and packet matching for POSIX ICMP sockets.
 */

#ifndef XOS_LINK_PROBE_BACKEND_POSIX_ICMP_H
#define XOS_LINK_PROBE_BACKEND_POSIX_ICMP_H

#include "../socket.h"

#include <cstdint>
#include <optional>
#include <span>

namespace XOS::LinkProbe::Detail {

/**
 * @brief Open an ICMP socket using the system's supported privilege model.
 * @param family Native IP address family.
 * @param protocol ICMP or ICMPv6 protocol number.
 * @param useErrorQueue Set when the kernel assigns identifiers and queues ICMP errors.
 * @return Owned descriptor or the invalid sentinel, with errno set on failure.
 */
[[nodiscard]] SocketHandle OpenIcmp(int family, int protocol, bool& useErrorQueue) noexcept;

#if defined(XOS_LINK_PROBE_LINUX_ERROR_QUEUE)
/**
 * @brief Read a Linux extended ICMP error associated with this probe's socket.
 * @param socket Borrowed descriptor with the IP error queue enabled.
 * @param family Native IP family.
 * @param start Monotonic transmission timestamp.
 * @return Classified sample if the kernel supplied an applicable error.
 */
[[nodiscard]] std::optional<Sample>
ReadIcmpError(SocketHandle socket, int family, Clock::time_point start);
#endif

/**
 * @brief Identify an ICMP response that belongs to the outstanding echo request.
 * @param packet Received bytes, including the outer IPv4 header when present.
 * @param request Outgoing ICMP request bytes with the assigned identifier.
 * @param target Resolved destination for the request.
 * @param responder Address reported by recvfrom.
 * @return The reply classification when the packet matches.
 */
[[nodiscard]] std::optional<Status> MatchIcmp(
    std::span<const std::uint8_t> packet,
    std::span<const std::uint8_t> request,
    const Address&                target,
    const Address&                responder) noexcept;

}  // namespace XOS::LinkProbe::Detail

#endif  // XOS_LINK_PROBE_BACKEND_POSIX_ICMP_H
