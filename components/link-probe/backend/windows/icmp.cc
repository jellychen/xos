/**
 * @file backend/windows/icmp.cc
 * @brief Runs unprivileged Windows ICMP probes through IP Helper.
 */

#include "../echo-socket.h"

#include <windows.h>
#include <iphlpapi.h>
#include <icmpapi.h>

#include <array>
#include <cstddef>
#include <cstring>

namespace XOS::LinkProbe::Detail {
namespace {

/**
 * @brief Translate an IP Helper status into a portable classification.
 * @param code IP status or Win32 error from the echo API.
 * @return Portable diagnostic outcome.
 */
Status Classify(DWORD code) noexcept {
    switch (code) {
    case IP_SUCCESS:                 return Status::REACHED;
    case IP_TTL_EXPIRED_TRANSIT:     return Status::HOP_LIMIT;
    case IP_REQ_TIMED_OUT:
    case ERROR_TIMEOUT:              return Status::TIMEOUT;
    case IP_DEST_NET_UNREACHABLE:
    case IP_DEST_HOST_UNREACHABLE:
    case IP_DEST_PROT_UNREACHABLE:
    case IP_DEST_PORT_UNREACHABLE:
    case IP_DEST_UNREACHABLE:
    case IP_BAD_ROUTE:
    case ERROR_NETWORK_UNREACHABLE:
    case ERROR_HOST_UNREACHABLE:     return Status::UNREACHABLE;
    case ERROR_ACCESS_DENIED:        return Status::PERMISSION_DENIED;
    case ERROR_NOT_SUPPORTED:
    case ERROR_CALL_NOT_IMPLEMENTED: return Status::UNSUPPORTED;
    default:                         return Status::SYSTEM_ERROR;
    }
}

/**
 * @brief Convert a parsed IP Helper response into a probe sample.
 * @param address Responder address copied from the reply.
 * @param code Native IP status.
 * @param milliseconds Round trip reported by Windows, in milliseconds.
 * @return Portable outcome and response metadata when available.
 */
Sample Reply(const Address& address, DWORD code, DWORD milliseconds) {
    const auto status = Classify(code);
    if (status != Status::REACHED && status != Status::HOP_LIMIT && status != Status::UNREACHABLE) {
        return {.status_ = status, .native_error_ = static_cast<int>(code)};
    }
    return {
        .status_       = status,
        .address_      = FormatAddress(address),
        .rtt_          = std::chrono::milliseconds(milliseconds),
        .native_error_ = static_cast<int>(code),
    };
}

}  // namespace

/**
 * @brief Close the IP Helper handle shared by the diagnostic.
 */
EchoSocket::~EchoSocket() {
    if (handle_ != nullptr) {
        IcmpCloseHandle(handle_);
    }
}

/**
 * @brief Send an Echo Request through the diagnostic's IP Helper handle.
 * @param address Resolved destination and optional IPv6 scope.
 * @param hopLimit Send limit, or zero to use the system default.
 * @param timeout Maximum wait in milliseconds.
 * @param stop Cancellation token observed before and after the synchronous kernel call.
 * @return Status, numeric responder and round trip when a reply is available.
 */
Sample EchoSocket::Send(
    const Address&            address,
    int                       hopLimit,
    std::chrono::milliseconds timeout,
    XOS::Common::StopToken    stop) {
    const bool ipv6 = address.GetFamily() == AF_INET6;
    if (handle_ == nullptr) {
        const auto handle = ipv6 ? Icmp6CreateFile() : IcmpCreateFile();
        if (handle == INVALID_HANDLE_VALUE) {
            const DWORD error = GetLastError();
            return {.status_ = Classify(error), .native_error_ = static_cast<int>(error)};
        }
        handle_ = handle;
    }

    // The response storage includes room for an ICMP error and the internal I/O status.
    alignas(std::max_align_t) std::array<std::byte, 256> buffer{};
    std::array<unsigned char, 8>                         payload{};
    // Also zero the padding read as the options pointer by the 32-bit layout.
    IP_OPTION_INFORMATION options;
    std::memset(&options, 0, sizeof(options));
    options.Ttl               = static_cast<unsigned char>(hopLimit);
    auto*      requestOptions = hopLimit == 0 ? nullptr : &options;
    const auto wait           = static_cast<DWORD>(timeout.count());
    const auto requestSize    = static_cast<WORD>(payload.size());
    const auto replySize      = static_cast<DWORD>(buffer.size());

    if (stop.stop_requested()) {
        return {.status_ = Status::CANCELLED};
    }
    DWORD replies = 0;
    if (ipv6) {
        // An unspecified source lets Windows select the outgoing interface and address.
        sockaddr_in6 source{};
        sockaddr_in6 target{};
        source.sin6_family = AF_INET6;
        std::memcpy(&target, address.Data(), sizeof(target));
        replies = Icmp6SendEcho2(
            handle_,
            nullptr,
            nullptr,
            nullptr,
            &source,
            &target,
            payload.data(),
            requestSize,
            requestOptions,
            buffer.data(),
            replySize,
            wait);
    } else {
        const auto* target = reinterpret_cast<const sockaddr_in*>(address.Data());
        replies            = IcmpSendEcho(
            handle_,
            target->sin_addr.s_addr,
            payload.data(),
            requestSize,
            requestOptions,
            buffer.data(),
            replySize,
            wait);
    }
    const DWORD error = replies == 0 ? GetLastError() : IP_SUCCESS;
    if (stop.stop_requested()) {
        return {.status_ = Status::CANCELLED};
    }
    if (replies == 0) {
        return {
            .status_       = error != IP_SUCCESS ? Classify(error) : Status::SYSTEM_ERROR,
            .native_error_ = static_cast<int>(error)};
    }

    Address responder;
    if (ipv6) {
        ICMPV6_ECHO_REPLY reply{};
        std::memcpy(&reply, buffer.data(), sizeof(reply));
        sockaddr_in6 ip{};
        ip.sin6_family   = AF_INET6;
        ip.sin6_scope_id = ntohl(reply.Address.sin6_scope_id);
        std::memcpy(&ip.sin6_addr, reply.Address.sin6_addr, sizeof(ip.sin6_addr));
        std::memcpy(&responder.storage_, &ip, sizeof(ip));
        responder.size_ = sizeof(ip);
        return Reply(responder, reply.Status, reply.RoundTripTime);
    }

    // Address, status and RTT have the same layout in 32- and 64-bit IPv4 replies.
    ICMP_ECHO_REPLY reply{};
    std::memcpy(&reply, buffer.data(), sizeof(reply));
    sockaddr_in ip{};
    ip.sin_family      = AF_INET;
    ip.sin_addr.s_addr = reply.Address;
    std::memcpy(&responder.storage_, &ip, sizeof(ip));
    responder.size_ = sizeof(ip);
    return Reply(responder, reply.Status, reply.RoundTripTime);
}

}  // namespace XOS::LinkProbe::Detail
