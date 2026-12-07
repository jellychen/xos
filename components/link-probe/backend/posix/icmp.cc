/**
 * @file backend/posix/icmp.cc
 * @brief Sends and receives bounded ICMP Echo probes through POSIX sockets.
 */

#include "../echo-socket.h"
#include "icmp.h"

#include <array>
#include <atomic>
#include <cerrno>
#include <cstring>
#include <utility>

#include <netinet/icmp6.h>
#include <netinet/ip.h>
#include <netinet/ip_icmp.h>
#include <unistd.h>

namespace XOS::LinkProbe::Detail {
namespace {

/**
 * @brief Fixed-size Echo message with space for a per-process probe token.
 */
using EchoPacket = std::array<std::uint8_t, 16>;

/**
 * @brief Build one Echo Request with a token to distinguish concurrent and delayed replies.
 * @param ipv6 Whether to use the ICMPv6 message format.
 * @return Packet bytes before assigning a kernel identifier or IPv4 checksum.
 */
EchoPacket MakeRequest(bool ipv6) noexcept {
    // The process and monotonic clock seed differentiate independently started diagnostics.
    static const auto seed = static_cast<std::uint64_t>(Clock::now().time_since_epoch().count()) ^
                             (static_cast<std::uint64_t>(getpid()) << 32);
    static std::atomic<std::uint64_t> next{seed};
    const auto                        token = next.fetch_add(1, std::memory_order_relaxed);
    EchoPacket                        request{};
    request[0] = ipv6 ? ICMP6_ECHO_REQUEST : ICMP_ECHO;
    for (std::size_t index = 0; index < 8; ++index) {
        request[8 + index] = static_cast<std::uint8_t>(token >> (8 * index));
    }
    // An ICMP error may quote only the header, so also put unique low bits there.
    // Keep the low bits in the sequence when Linux replaces the identifier.
    std::memcpy(request.data() + 4, request.data() + 10, 2);
    std::memcpy(request.data() + 6, request.data() + 8, 2);
    return request;
}

/**
 * @brief Fill the IPv4 ICMP one's-complement checksum in network byte order.
 * @param request Echo message with its final identifier and a zero checksum.
 */
void SetChecksum(EchoPacket& request) noexcept {
    std::uint32_t sum = 0;
    for (std::size_t index = 0; index < request.size(); index += 2) {
        sum += (std::uint32_t{request[index]} << 8) | request[index + 1];
    }
    sum        = (sum & 0xffff) + (sum >> 16);
    sum        = (sum & 0xffff) + (sum >> 16);
    request[2] = static_cast<std::uint8_t>(~sum >> 8);
    request[3] = static_cast<std::uint8_t>(~sum);
}

/**
 * @brief Bind a Linux ping socket and read the identifier assigned by the kernel.
 * @param socket Borrowed ping socket descriptor.
 * @param ipv6 Whether the socket uses IPv6.
 * @param request Echo message that will carry the assigned identifier.
 * @return Zero on success or the native error on bind or lookup failure.
 */
int AssignKernelIdentifier(SocketHandle socket, bool ipv6, EchoPacket& request) noexcept {
    // Linux exposes the Echo identifier as the local datagram port.
    Address local;
    if (ipv6) {
        sockaddr_in6 any{};
        any.sin6_family = AF_INET6;
        local.size_     = sizeof(any);
        std::memcpy(&local.storage_, &any, sizeof(any));
    } else {
        sockaddr_in any{};
        any.sin_family = AF_INET;
        local.size_    = sizeof(any);
        std::memcpy(&local.storage_, &any, sizeof(any));
    }
    if (bind(socket, local.Data(), local.size_) != 0 ||
        getsockname(socket, local.Data(), &local.size_) != 0) {
        return errno;
    }
    const auto identifier = ipv6 ? reinterpret_cast<const sockaddr_in6*>(local.Data())->sin6_port
                                 : reinterpret_cast<const sockaddr_in*>(local.Data())->sin_port;
    std::memcpy(request.data() + 4, &identifier, sizeof(identifier));
    return 0;
}

/**
 * @brief Read the first matching answer before the monotonic deadline.
 * @param socket Borrowed descriptor for this Echo Request.
 * @param target Resolved destination.
 * @param request Outgoing bytes with the correct local identifier.
 * @param useErrorQueue Whether Linux associates ICMP errors with this descriptor.
 * @param start Transmission timestamp.
 * @param deadline Probe deadline.
 * @param stop Cancellation token.
 * @return Classified sample, including timeouts and local failures.
 */
Sample ReceiveEcho(
    SocketHandle           socket,
    const Address&         target,
    const EchoPacket&      request,
    bool                   useErrorQueue,
    Clock::time_point      start,
    Clock::time_point      deadline,
    XOS::Common::StopToken stop) {
    // The buffer fits a full-sized ICMP error with its quoted packet.
    std::array<std::uint8_t, 2048> buffer;
    while (true) {
        int error = 0;
        switch (WaitSocket(socket, false, deadline, stop, error)) {
        case WaitStatus::TIMEOUT:     return {.status_ = Status::TIMEOUT};
        case WaitStatus::CANCELLED:   return {.status_ = Status::CANCELLED};
        case WaitStatus::POLL_FAILED: return SocketError(error);
        case WaitStatus::READY:       break;
        }

#if defined(XOS_LINK_PROBE_LINUX_ERROR_QUEUE)
        // Linux delivers ping-socket errors through ancillary data rather than raw ICMP.
        if (useErrorQueue) {
            if (auto sample = ReadIcmpError(socket, target.GetFamily(), start)) {
                if (stop.stop_requested()) {
                    return {.status_ = Status::CANCELLED};
                }
                if (Clock::now() >= deadline) {
                    return {.status_ = Status::TIMEOUT};
                }
                return std::move(*sample);
            }
        }
#else
        (void)useErrorQueue;
#endif

        Address    responder;
        const auto received =
            recvfrom(socket, buffer.data(), buffer.size(), 0, responder.Data(), &responder.size_);
        if (received < 0) {
            error = errno;
            if (error == EAGAIN || error == EWOULDBLOCK || error == EINTR) {
                continue;
            }
            return SocketError(error);
        }

        const auto status = MatchIcmp(
            std::span(buffer).first(static_cast<std::size_t>(received)),
            request,
            target,
            responder);
        if (status) {
            if (stop.stop_requested()) {
                return {.status_ = Status::CANCELLED};
            }
            const auto arrived = Clock::now();
            if (arrived >= deadline) {
                return {.status_ = Status::TIMEOUT};
            }
            return {
                .status_  = *status,
                .address_ = *status == Status::REACHED ? std::string{} : FormatAddress(responder),
                .rtt_     = std::chrono::duration_cast<std::chrono::microseconds>(arrived - start),
            };
        }
    }
}

}  // namespace

/**
 * @brief Release the current ICMP descriptor through its resource owner.
 */
EchoSocket::~EchoSocket() = default;

/**
 * @brief Reuse a raw-format ICMP socket while keeping kernel error queues probe-local.
 * @param address Destination for the probe.
 * @param hopLimit Outgoing TTL or Hop Limit, or zero to preserve the system default.
 * @param timeout Maximum response wait in milliseconds.
 * @param stop Cancellation token.
 * @return Matching response or classified failure.
 */
Sample EchoSocket::Send(
    const Address&            address,
    int                       hopLimit,
    std::chrono::milliseconds timeout,
    XOS::Common::StopToken    stop) {
    const bool ipv6 = address.GetFamily() == AF_INET6;

    // A Linux error queue can report a late error without the sequence bytes it quoted.
    if (use_error_queue_) {
        socket_.reset();
    }
    if (!socket_) {
        socket_.emplace(OpenIcmp(
            address.GetFamily(), ipv6 ? int{IPPROTO_ICMPV6} : int{IPPROTO_ICMP}, use_error_queue_));
        if (socket_->Get() == kInvalidSocket) {
            const int error = errno;
            socket_.reset();
            return SocketError(error);
        }
        if (const auto error = SetNonblocking(socket_->Get()); error != 0) {
            socket_.reset();
            return SocketError(error);
        }
        hop_limit_ = 0;
    }

    // A new descriptor already has the system limit. Probes at the same hop reuse their limit.
    const auto socket = socket_->Get();
    if (hopLimit != hop_limit_) {
        if (setsockopt(
                socket,
                ipv6 ? IPPROTO_IPV6 : IPPROTO_IP,
                ipv6 ? IPV6_UNICAST_HOPS : IP_TTL,
                &hopLimit,
                sizeof(hopLimit)) != 0) {
            return SocketError(errno);
        }
        hop_limit_ = hopLimit;
    }
    auto request = MakeRequest(ipv6);
    if (use_error_queue_) {
        if (const auto error = AssignKernelIdentifier(socket, ipv6, request); error != 0) {
            return SocketError(error);
        }
    }
    if (!ipv6) {
        SetChecksum(request);
    }
    // Keep one deadline when the send is interrupted or the kernel send queue is temporarily full.
    const auto deadline = Clock::now() + timeout;
    while (!stop.stop_requested()) {
        const auto start = Clock::now();
        if (start >= deadline) {
            return {.status_ = Status::TIMEOUT};
        }
        const auto sent =
            sendto(socket, request.data(), request.size(), 0, address.Data(), address.size_);
        if (sent >= 0) {
            if (static_cast<std::size_t>(sent) != request.size()) {
                return SocketError(EIO);
            }
            return ReceiveEcho(socket, address, request, use_error_queue_, start, deadline, stop);
        }
        int error = errno;
        if (error == EINTR) {
            continue;
        }
        if (error != EAGAIN && error != EWOULDBLOCK) {
            return SocketError(error);
        }
        switch (WaitSocket(socket, true, deadline, stop, error)) {
        case WaitStatus::TIMEOUT:     return {.status_ = Status::TIMEOUT};
        case WaitStatus::CANCELLED:   return {.status_ = Status::CANCELLED};
        case WaitStatus::POLL_FAILED: return SocketError(error);
        case WaitStatus::READY:       break;
        }
    }
    return {.status_ = Status::CANCELLED};
}

}  // namespace XOS::LinkProbe::Detail
