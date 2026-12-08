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
#include <memory>

namespace XOS::LinkProbe::Detail {
namespace {

/**
 * @brief Models the ICMPv6 reply ABI, including the packed IPv6 address.
 */
struct Icmp6Reply {
    /**
     * @brief Port and flow info before the network-order responder address and scope.
     */
    std::array<std::byte, sizeof(USHORT) + sizeof(ULONG)> port_and_flow_;
    std::array<std::byte, sizeof(in6_addr)>               address_;
    std::array<std::byte, sizeof(ULONG)>                  scope_;

    /**
     * @brief Aligned IP status and round-trip time in milliseconds.
     */
    DWORD status_;
    DWORD milliseconds_;
};

// Some MinGW headers omit the packing of IPV6_ADDRESS_EX.
static_assert(offsetof(Icmp6Reply, address_) == 6);
static_assert(offsetof(Icmp6Reply, scope_) == 22);
static_assert(offsetof(Icmp6Reply, status_) == 28);
static_assert(offsetof(Icmp6Reply, milliseconds_) == 32);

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
 * @param deadline Absolute deadline for the reply.
 * @param stop Cancellation token observed before submission and after native completion.
 * @param waitState Readiness interest owned by the caller.
 * @return Status, numeric responder and round trip when a reply is available.
 */
IoTask<Sample> EchoSocket::Send(
    const Address&         address,
    int                    hopLimit,
    Clock::time_point      deadline,
    XOS::Common::StopToken stop,
    IoWait&                waitState) {
    const bool ipv6 = address.GetFamily() == AF_INET6;
    if (handle_ == nullptr) {
        const auto handle = ipv6 ? Icmp6CreateFile() : IcmpCreateFile();
        if (handle == INVALID_HANDLE_VALUE) {
            const DWORD error = GetLastError();
            co_return Sample{.status_ = Classify(error), .native_error_ = static_cast<int>(error)};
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
    const auto requestSize    = static_cast<WORD>(payload.size());
    const auto replySize      = static_cast<DWORD>(buffer.size());

    if (stop.stop_requested()) {
        co_return Sample{.status_ = Status::CANCELLED};
    }
    const std::unique_ptr<void, decltype(&CloseHandle)> event(
        CreateEventW(nullptr, TRUE, FALSE, nullptr), CloseHandle);
    if (!event) {
        co_return SocketError(static_cast<int>(GetLastError()));
    }
    const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now());
    if (remaining <= std::chrono::milliseconds::zero()) {
        co_return Sample{.status_ = Status::TIMEOUT};
    }
    const auto wait = static_cast<DWORD>(remaining.count());

    // An unspecified source lets Windows select the outgoing interface and address.
    sockaddr_in6 source{};
    sockaddr_in6 target6{};
    DWORD        replies = 0;
    if (ipv6) {
        source.sin6_family = AF_INET6;
        std::memcpy(&target6, address.Data(), sizeof(target6));
        replies = Icmp6SendEcho2(
            handle_,
            event.get(),
            nullptr,
            nullptr,
            &source,
            &target6,
            payload.data(),
            requestSize,
            requestOptions,
            buffer.data(),
            replySize,
            wait);
    } else {
        const auto* target = reinterpret_cast<const sockaddr_in*>(address.Data());
        replies            = IcmpSendEcho2(
            handle_,
            event.get(),
            nullptr,
            nullptr,
            target->sin_addr.s_addr,
            payload.data(),
            requestSize,
            requestOptions,
            buffer.data(),
            replySize,
            wait);
    }
    DWORD error = replies == 0 ? GetLastError() : IP_SUCCESS;
    if (replies == 0 && error == ERROR_IO_PENDING) {
        // The response buffer stays in the coroutine until the IP Helper has finished with it.
        const auto outcome = co_await waitState.Ready(event.get(), false, deadline, handle_);
        if (outcome == WaitStatus::CANCELLED) {
            co_return Sample{.status_ = Status::CANCELLED};
        }
        if (outcome == WaitStatus::TIMEOUT) {
            co_return Sample{.status_ = Status::TIMEOUT};
        }
        if (outcome == WaitStatus::POLL_FAILED) {
            co_return SocketError(waitState.error_);
        }
        replies = ipv6 ? Icmp6ParseReplies(buffer.data(), replySize)
                       : IcmpParseReplies(buffer.data(), replySize);
        error   = replies == 0 ? GetLastError() : IP_SUCCESS;
    }
    if (stop.stop_requested()) {
        co_return Sample{.status_ = Status::CANCELLED};
    }
    if (Clock::now() >= deadline) {
        co_return Sample{.status_ = Status::TIMEOUT};
    }
    if (replies == 0) {
        co_return Sample{
            .status_       = error != IP_SUCCESS ? Classify(error) : Status::SYSTEM_ERROR,
            .native_error_ = static_cast<int>(error)};
    }

    Address responder;
    if (ipv6) {
        Icmp6Reply reply{};
        std::memcpy(&reply, buffer.data(), sizeof(reply));
        ULONG scope = 0;
        std::memcpy(&scope, reply.scope_.data(), reply.scope_.size());
        sockaddr_in6 ip{};
        ip.sin6_family   = AF_INET6;
        ip.sin6_scope_id = ntohl(scope);
        std::memcpy(&ip.sin6_addr, reply.address_.data(), reply.address_.size());
        std::memcpy(&responder.storage_, &ip, sizeof(ip));
        responder.size_ = sizeof(ip);
        co_return Reply(responder, reply.status_, reply.milliseconds_);
    }

    // Address, status and RTT have the same layout in 32- and 64-bit IPv4 replies.
    ICMP_ECHO_REPLY reply{};
    std::memcpy(&reply, buffer.data(), sizeof(reply));
    sockaddr_in ip{};
    ip.sin_family      = AF_INET;
    ip.sin_addr.s_addr = reply.Address;
    std::memcpy(&responder.storage_, &ip, sizeof(ip));
    responder.size_ = sizeof(ip);
    co_return Reply(responder, reply.Status, reply.RoundTripTime);
}

}  // namespace XOS::LinkProbe::Detail
