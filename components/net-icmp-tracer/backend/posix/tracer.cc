/**
 * @file backend/posix/tracer.cc
 * @brief Sends and correlates native IPv4 and IPv6 ICMP socket probes.
 */

#include "tracer.h"
#include "../../native-tracer.h"

#include "../../../../common/functional/scope-exit.h"

#include <array>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>

#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

namespace XOS::NetIcmpTracer::Detail {

/**
 * @brief Classify ICMP errors that describe the current route hop.
 * @param ipv6 True for ICMPv6.
 * @param type ICMP message type.
 * @param code Type-specific ICMP code.
 * @return Hop status, or empty for messages unrelated to tracing.
 */
std::optional<HopStatus> ClassifyReply(bool ipv6, std::uint8_t type, std::uint8_t code) {
    if (type == (ipv6 ? 3 : 11) && code == 0) {
        return HopStatus::TIME_EXCEEDED;
    }
    if (type == (ipv6 ? 1 : 3)) {
        return HopStatus::UNREACHABLE;
    }
    return {};
}

namespace {

/**
 * @brief Use a monotonic clock to bound each probe and measure its round-trip time.
 */
using Clock = std::chrono::steady_clock;

/**
 * @brief Probe serial derived from process ID and time to distinguish unconnected sockets.
 */
std::atomic<std::uint32_t> nextProbe{
    static_cast<std::uint32_t>(Clock::now().time_since_epoch().count()) ^
    (static_cast<std::uint32_t>(getpid()) << 16)};

/**
 * @brief Build a probe header with an IPv4 checksum or a kernel-supplied IPv6 checksum.
 * @param ipv6 True for ICMPv6.
 * @param identifier Echo identifier for raw and Darwin sockets.
 * @param sequence Echo sequence number for this probe.
 * @return Header in network byte order.
 */
EchoHeader MakeRequest(bool ipv6, std::uint16_t identifier, std::uint16_t sequence) {
    // The type and code lead the checksum, identifier and sequence words.
    EchoHeader request{
        static_cast<std::uint8_t>(ipv6 ? 128 : 8),
        0,
        0,
        0,
        static_cast<std::uint8_t>(identifier >> 8),
        static_cast<std::uint8_t>(identifier),
        static_cast<std::uint8_t>(sequence >> 8),
        static_cast<std::uint8_t>(sequence)};
    if (!ipv6) {
        // End-around carry can itself overflow by one bit, so fold twice.
        unsigned int sum    = (request[0] << 8) + identifier + sequence;
        sum                 = (sum & 0xffff) + (sum >> 16);
        sum                 = (sum & 0xffff) + (sum >> 16);
        const auto checksum = static_cast<std::uint16_t>(~sum);
        request[2]          = static_cast<std::uint8_t>(checksum >> 8);
        request[3]          = static_cast<std::uint8_t>(checksum);
    }
    return request;
}

/**
 * @brief Return the source or destination bytes in a native socket address.
 * @param address IPv4 or IPv6 socket address.
 * @return Borrowed byte view valid while the address lives.
 */
std::span<const unsigned char> AddressBytes(const sockaddr* address) {
    if (address->sa_family == AF_INET6) {
        const auto& ip = reinterpret_cast<const sockaddr_in6*>(address)->sin6_addr;
        return {reinterpret_cast<const unsigned char*>(&ip), sizeof(ip)};
    }
    const auto& ip = reinterpret_cast<const sockaddr_in*>(address)->sin_addr;
    return {reinterpret_cast<const unsigned char*>(&ip), sizeof(ip)};
}

/**
 * @brief Strip an IPv4 header with options or the fixed IPv6 header of an emitted probe.
 * @param packet Complete IP header followed by any quoted payload.
 * @param ipv6 True when the packet is IPv6.
 * @return ICMP payload, or empty for a truncated or unrelated packet.
 */
std::span<const std::uint8_t> IcmpPayload(std::span<const std::uint8_t> packet, bool ipv6) {
    if (ipv6) {
        // The module sends no IPv6 extension headers.
        if (packet.size() < 40 || (packet[0] >> 4) != 6 || packet[6] != IPPROTO_ICMPV6) {
            return {};
        }
        return packet.subspan(40);
    }

    if (packet.size() < 20 || (packet[0] >> 4) != 4 || packet[9] != IPPROTO_ICMP) {
        return {};
    }
    const std::size_t length = (packet[0] & 0x0f) * 4u;
    return length >= 20 && length <= packet.size() ? packet.subspan(length)
                                                   : std::span<const std::uint8_t>{};
}

/**
 * @brief Decode a normal socket reply and verify it belongs to the current probe.
 * @param packet Bytes read from the socket, with an outer IP header on IPv4 raw sockets.
 * @param sender Socket address that sent the reply.
 * @param destination Address that received the probe.
 * @param request Current outgoing ICMP header.
 * @param pingSocket True for Linux datagram ping sockets, which the kernel demultiplexes.
 * @return A matching hop status, or empty for unrelated and truncated messages.
 */
std::optional<HopStatus> DecodeReply(
    std::span<const std::uint8_t> packet,
    const sockaddr*               sender,
    const sockaddr*               destination,
    const EchoHeader&             request,
    bool                          pingSocket) {
    const bool ipv6 = destination->sa_family == AF_INET6;
    if (sender->sa_family != destination->sa_family) {
        return {};
    }
    if (!ipv6 && !pingSocket) {
        // Darwin datagram ICMP and IPv4 raw sockets deliver the outer IPv4 header.
        packet = IcmpPayload(packet, false);
    }
    if (packet.size() < request.size()) {
        return {};
    }

    // Both Echo Replies and error quotes must identify the selected destination.
    const auto target = AddressBytes(destination);
    if (packet[0] == (ipv6 ? 129 : 0) && packet[1] == 0) {
        // The kernel manages the identifier on Linux ping sockets. Other sockets share input.
        if (std::memcmp(AddressBytes(sender).data(), target.data(), target.size()) == 0 &&
            std::memcmp(packet.data() + 6, request.data() + 6, 2) == 0 &&
            (pingSocket || std::memcmp(packet.data() + 4, request.data() + 4, 2) == 0)) {
            return HopStatus::ECHO_REPLY;
        }
        return {};
    }

    // Linux ping sockets deliver errors via the error queue. Other sockets get the quoted probe.
    const auto status = ClassifyReply(ipv6, packet[0], packet[1]);
    if (pingSocket || !status) {
        return {};
    }
    const auto quoted = packet.subspan(request.size());
    const auto echo   = IcmpPayload(quoted, ipv6);
    if (echo.size() < request.size() ||
        std::memcmp(quoted.data() + (ipv6 ? 24 : 16), target.data(), target.size()) != 0 ||
        echo[0] != request[0] || echo[1] != 0 ||
        std::memcmp(echo.data() + 4, request.data() + 4, 4) != 0) {
        return {};
    }
    return status;
}

/**
 * @brief Map a POSIX failure that did not produce a reply.
 * @param error errno from a failed socket operation.
 * @return Terminal status associated with the failure.
 */
TraceStatus ClassifyError(int error) {
    switch (error) {
    case EACCES:
    case EPERM:           return TraceStatus::PERMISSION_DENIED;
    case EAFNOSUPPORT:
    case EPROTONOSUPPORT:
    case ENOPROTOOPT:
    case EPROTOTYPE:
    case EOPNOTSUPP:
    case ENOSYS:          return TraceStatus::UNSUPPORTED;
    case EHOSTUNREACH:
    case ENETUNREACH:
    case EHOSTDOWN:
    case ENETDOWN:        return TraceStatus::UNREACHABLE;
    default:              return TraceStatus::SYSTEM_ERROR;
    }
}

/**
 * @brief Wait until this probe receives a matching reply or reaches its deadline.
 * @param socket Open nonblocking ICMP socket.
 * @param address Resolved trace destination.
 * @param request Current outgoing Echo header.
 * @param pingSocket True for Linux datagram ping sockets.
 * @param started Monotonic timestamp taken before sending.
 * @param deadline Absolute per-hop deadline.
 * @param hop Output entry for the current probe.
 * @return Zero for a reply or timeout, or the native failure.
 */
int WaitForReply(
    int               socket,
    const addrinfo&   address,
    const EchoHeader& request,
    bool              pingSocket,
    Clock::time_point started,
    Clock::time_point deadline,
    TraceHop&         hop) {
    // Even a steady stream of unrelated ICMP packets cannot extend the per-hop deadline.
    for (auto now = Clock::now(); now < deadline; now = Clock::now()) {
        pollfd     ready{socket, POLLIN, 0};
        const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - now);
        const int  count     = poll(&ready, 1, static_cast<int>(remaining.count()));
        if (count < 0) {
            if (errno == EINTR) {
                continue;
            }
            return errno;
        }
        if (count == 0) {
            break;
        }
        if ((ready.revents & (POLLHUP | POLLNVAL)) != 0) {
            return EBADF;
        }

#if defined(__linux__)
        if (pingSocket && (ready.revents & POLLERR) != 0 &&
            ReadLinuxSocketError(socket, address.ai_family == AF_INET6, request, hop)) {
            hop.round_trip_time_ =
                std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - started);
            return 0;
        }
#endif
        if ((ready.revents & POLLIN) == 0) {
            if (!pingSocket && (ready.revents & POLLERR) != 0) {
                // A raw socket error is local and is cleared by reading SO_ERROR.
                int       error  = 0;
                socklen_t length = sizeof(error);
                if (getsockopt(socket, SOL_SOCKET, SO_ERROR, &error, &length) != 0) {
                    return errno;
                }
                if (error != 0) {
                    return error;
                }
            }
            // An older probe's error may still be in the Linux queue. Keep the same deadline.
            continue;
        }

        // Only the headers of Echo and ICMP errors are needed to correlate the reply.
        std::array<std::uint8_t, 512> packet{};
        sockaddr_storage              sender{};
        socklen_t                     length = sizeof(sender);
        const auto                    size   = recvfrom(
            socket,
            packet.data(),
            packet.size(),
            MSG_DONTWAIT,
            reinterpret_cast<sockaddr*>(&sender),
            &length);
        if (size < 0) {
            // Ping sockets may have latched an ICMP network error since poll returned.
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR ||
                (pingSocket && (errno == EHOSTUNREACH || errno == ENETUNREACH ||
                                errno == ECONNREFUSED || errno == EMSGSIZE || errno == EPROTO))) {
                continue;
            }
            return errno;
        }

        const auto* peer   = reinterpret_cast<const sockaddr*>(&sender);
        const auto  status = DecodeReply(
            std::span(packet).first(static_cast<std::size_t>(size)),
            peer,
            address.ai_addr,
            request,
            pingSocket);
        if (status) {
            hop.status_  = *status;
            hop.address_ = FormatAddress(peer, length);
            hop.round_trip_time_ =
                std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - started);
            return 0;
        }
    }
    return 0;
}

/**
 * @brief Apply the hop limit and send one ICMP probe on the selected socket.
 * @param socket Open ICMP socket.
 * @param address Resolved IPv4 or IPv6 destination.
 * @param pingSocket True for Linux datagram ping sockets.
 * @param identifier Echo identifier for this trace.
 * @param sequence Echo sequence for this hop, including distinct ranges on shared sockets.
 * @param options Validated timeout.
 * @param hop Output entry whose hop limit specifies this probe's TTL.
 * @return Zero for a response or timeout, or the native failure.
 */
int ProbeHop(
    int                 socket,
    const addrinfo&     address,
    bool                pingSocket,
    std::uint16_t       identifier,
    std::uint16_t       sequence,
    const TraceOptions& options,
    TraceHop&           hop) {
    const bool ipv6 = address.ai_family == AF_INET6;
    if (setsockopt(
            socket,
            ipv6 ? IPPROTO_IPV6 : IPPROTO_IP,
            ipv6 ? IPV6_UNICAST_HOPS : IP_TTL,
            &hop.hop_limit_,
            sizeof(hop.hop_limit_)) != 0) {
        return errno;
    }

    const auto request  = MakeRequest(ipv6, identifier, sequence);
    const auto started  = Clock::now();
    const auto deadline = started + options.timeout_;
    // Retry signals without extending the deadline for this hop.
    while (Clock::now() < deadline) {
        if (sendto(
                socket,
                request.data(),
                request.size(),
                MSG_DONTWAIT,
                address.ai_addr,
                address.ai_addrlen) >= 0) {
            return WaitForReply(socket, address, request, pingSocket, started, deadline, hop);
        }
        if (errno != EINTR) {
            return errno;
        }
    }
    return 0;
}

}  // namespace

/**
 * @brief Open a POSIX ICMP socket and probe the selected destination.
 * @param address Resolved unicast IPv4 or IPv6 address.
 * @param options Validated hop bounds and timeout.
 * @param result Destination, hop output and completion status.
 */
void TraceAddress(const addrinfo& address, const TraceOptions& options, TraceResult& result) {
    const bool ipv6     = address.ai_family == AF_INET6;
    const int  protocol = ipv6 ? static_cast<int>(IPPROTO_ICMPV6) : static_cast<int>(IPPROTO_ICMP);
    int        socketHandle = -1;
    bool       pingSocket   = false;

#if defined(__linux__)
    socketHandle = OpenLinuxPingSocket(address.ai_family, protocol);
    pingSocket   = socketHandle >= 0;
#elif defined(__APPLE__)
    socketHandle = OpenDarwinIcmpSocket(address.ai_family, protocol);
#endif

    // A privileged raw socket also works on systems without a ping socket.
    if (socketHandle < 0) {
#if defined(SOCK_CLOEXEC)
        socketHandle = socket(address.ai_family, SOCK_RAW | SOCK_CLOEXEC, protocol);
#else
        socketHandle = socket(address.ai_family, SOCK_RAW, protocol);
#endif
    }
    if (socketHandle < 0) {
        const int error      = errno;
        result.status_       = ClassifyError(error);
        result.native_error_ = error;
        return;
    }
    const auto cleanup = XOS::Common::ScopeExit([socketHandle]() noexcept { close(socketHandle); });
    if (fcntl(socketHandle, F_SETFD, FD_CLOEXEC) < 0) {
        const int error      = errno;
        result.status_       = ClassifyError(error);
        result.native_error_ = error;
        return;
    }

    // Allocate one identifier/sequence range per trace and leave 256 sequences for its probes.
    const auto serial     = nextProbe.fetch_add(256, std::memory_order_relaxed);
    const auto identifier = static_cast<std::uint16_t>((serial >> 16) ^ (serial & 0xff00));
    TraceHops(
        options,
        result,
        [&](TraceHop& hop) {
            const auto sequence = static_cast<std::uint16_t>(serial + hop.hop_limit_);
            return ProbeHop(socketHandle, address, pingSocket, identifier, sequence, options, hop);
        },
        ClassifyError);
}

}  // namespace XOS::NetIcmpTracer::Detail
