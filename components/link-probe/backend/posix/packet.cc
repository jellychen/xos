/**
 * @file backend/posix/packet.cc
 * @brief Matches IPv4 and IPv6 ICMP responses against the originating request.
 */

#include "icmp.h"

#include <algorithm>

#include <netinet/icmp6.h>
#include <netinet/ip.h>
#include <netinet/ip_icmp.h>

namespace XOS::LinkProbe::Detail {
namespace {

/**
 * @brief Number of bytes in an ICMP Echo or ICMP error's fixed header.
 */
constexpr std::size_t kIcmpHeaderSize = 8;

/**
 * @brief Read a network-order field after its caller has checked the header length.
 * @param field Address of the first of two available bytes.
 * @return The field as a host-order integer.
 */
std::size_t ReadLength(const std::uint8_t* field) noexcept {
    return (std::size_t{field[0]} << 8) | field[1];
}

/**
 * @brief Return the address bytes in their network representation.
 * @param address Native IPv4 or IPv6 endpoint.
 * @return A view valid for the lifetime of the endpoint.
 */
std::span<const std::uint8_t> IpBytes(const Address& address) noexcept {
    if (address.GetFamily() == AF_INET) {
        const auto* value = &reinterpret_cast<const sockaddr_in*>(address.Data())->sin_addr;
        return {reinterpret_cast<const std::uint8_t*>(value), sizeof(*value)};
    }
    if (address.GetFamily() == AF_INET6) {
        const auto* value = &reinterpret_cast<const sockaddr_in6*>(address.Data())->sin6_addr;
        return {reinterpret_cast<const std::uint8_t*>(value), sizeof(*value)};
    }
    return {};
}

/**
 * @brief Locate ICMP in a quoted packet with the destination expected for this probe.
 * @param packet Quoted IPv4 or IPv6 packet from the ICMP error.
 * @param target Expected destination.
 * @return Quoted ICMP header and any payload bytes delivered with it.
 */
std::span<const std::uint8_t> QuotedEcho(
    std::span<const std::uint8_t> packet,
    const Address&                target) noexcept {
    const auto ip = IpBytes(target);
    if (target.GetFamily() == AF_INET) {
        // The first IPv4 fragment carries the transport header, after any IPv4 options.
        if (packet.size() < 20 || packet[0] >> 4 != 4 || packet[9] != IPPROTO_ICMP ||
            (packet[6] & 0x1f) != 0 || packet[7] != 0 ||
            !std::equal(ip.begin(), ip.end(), packet.begin() + 16)) {
            return {};
        }
        const std::size_t offset         = (packet[0] & 0x0f) * 4;
        const auto        declaredLength = ReadLength(packet.data() + 2);
        if (offset < 20 || std::min(packet.size(), declaredLength) < offset + kIcmpHeaderSize) {
            return {};
        }
        return packet.subspan(offset);
    }

    // Sending ordinary Echo requests adds no IPv6 extension headers.
    if (packet.size() < 40 + kIcmpHeaderSize || packet[0] >> 4 != 6 ||
        ReadLength(packet.data() + 4) < kIcmpHeaderSize || packet[6] != IPPROTO_ICMPV6 ||
        !std::equal(ip.begin(), ip.end(), packet.begin() + 24)) {
        return {};
    }
    return packet.subspan(40);
}

/**
 * @brief Confirm the identifier and sequence in a quoted original Echo Request.
 * @param quoted ICMP bytes quoted by the router, possibly without a payload.
 * @param request Outgoing Echo Request, including its probe token.
 * @return True if the type, code, identifier, and sequence match.
 */
bool MatchesRequest(
    std::span<const std::uint8_t> quoted,
    std::span<const std::uint8_t> request) noexcept {
    // Routers need only return the transport header, and kernels may update its checksum.
    return quoted.size() >= kIcmpHeaderSize && quoted[0] == request[0] && quoted[1] == request[1] &&
           std::equal(quoted.begin() + 4, quoted.begin() + 8, request.begin() + 4);
}

}  // namespace

/**
 * @brief Decode an echo reply or a quoted error with bounds checks before reading fields.
 * @param packet Bytes returned by the socket.
 * @param request Original ICMP request with the outgoing identifier.
 * @param target Destination address of the request.
 * @param responder Source address of the received ICMP message.
 * @return A status when the packet belongs to this request.
 */
std::optional<Status> MatchIcmp(
    std::span<const std::uint8_t> packet,
    std::span<const std::uint8_t> request,
    const Address&                target,
    const Address&                responder) noexcept {
    if (!target.IsIp() || !responder.IsIp() || target.GetFamily() != responder.GetFamily()) {
        return {};
    }
    const bool ipv6 = target.GetFamily() == AF_INET6;
    if (!ipv6 && !packet.empty() && packet[0] >> 4 == 4) {
        const std::size_t header = (packet[0] & 0x0f) * 4;
        if (header < 20 || header > packet.size() || packet[9] != IPPROTO_ICMP) {
            return {};
        }
        packet = packet.subspan(header);
    }
    if (packet.size() < kIcmpHeaderSize || request.size() < kIcmpHeaderSize) {
        return {};
    }

    const auto type = packet[0];
    const auto code = packet[1];
    if (type == (ipv6 ? ICMP6_ECHO_REPLY : ICMP_ECHOREPLY) && code == 0) {
        if (ipv6) {
            const auto targetScope =
                reinterpret_cast<const sockaddr_in6*>(target.Data())->sin6_scope_id;
            const auto sourceScope =
                reinterpret_cast<const sockaddr_in6*>(responder.Data())->sin6_scope_id;
            if (targetScope != 0 && sourceScope != 0 && targetScope != sourceScope) {
                return {};
            }
        }
        // The entire echoed payload verifies the token, in addition to the address and ID.
        const auto ip     = IpBytes(target);
        const auto source = IpBytes(responder);
        if (packet.size() >= request.size() &&
            std::equal(ip.begin(), ip.end(), source.begin(), source.end()) &&
            std::equal(request.begin() + 4, request.end(), packet.begin() + 4)) {
            return Status::REACHED;
        }
        return {};
    }

    const bool expired     = type == (ipv6 ? ICMP6_TIME_EXCEEDED : ICMP_TIMXCEED) && code == 0;
    const bool unreachable = type == (ipv6 ? ICMP6_DST_UNREACH : ICMP_UNREACH);
    if ((expired || unreachable) &&
        MatchesRequest(QuotedEcho(packet.subspan(kIcmpHeaderSize), target), request)) {
        return expired ? Status::HOP_LIMIT : Status::UNREACHABLE;
    }
    return {};
}

}  // namespace XOS::LinkProbe::Detail
