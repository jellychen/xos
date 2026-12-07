/**
 * @file backend/windows/tracer.cc
 * @brief Uses the Windows ICMP helper API to probe IPv4 and IPv6 hops.
 */

#include "../../native-tracer.h"

#include <array>
#include <cstddef>
#include <cstring>
#include <memory>

#include <windows.h>
#include <iphlpapi.h>
#include <icmpapi.h>

namespace XOS::NetIcmpTracer::Detail {
namespace {

/**
 * @brief Map Windows networking failures that did not produce an ICMP reply.
 * @param error Win32, Winsock or IP helper error code.
 * @return Terminal trace status for the failure.
 */
TraceStatus ClassifyError(DWORD error) {
    switch (error) {
    case ERROR_ACCESS_DENIED:
    case WSAEACCES:                  return TraceStatus::PERMISSION_DENIED;
    case ERROR_CALL_NOT_IMPLEMENTED:
    case ERROR_NOT_SUPPORTED:
    case WSAEAFNOSUPPORT:
    case WSAEPROTONOSUPPORT:         return TraceStatus::UNSUPPORTED;
    case ERROR_NETWORK_UNREACHABLE:
    case ERROR_HOST_UNREACHABLE:
    case WSAENETUNREACH:
    case WSAEHOSTUNREACH:
    case IP_BAD_ROUTE:               return TraceStatus::UNREACHABLE;
    default:                         return TraceStatus::SYSTEM_ERROR;
    }
}

/**
 * @brief Record the outcome and numeric source of a Windows ICMP response.
 * @param status IP helper status, including errors returned without a reply buffer.
 * @param elapsed Round-trip time in milliseconds when a reply exists.
 * @param responder Numeric source when supplied by the IP helper.
 * @param hop Output entry for the current probe.
 * @return Zero for an ICMP response or timeout, otherwise the native failure code.
 */
DWORD RecordReply(DWORD status, DWORD elapsed, std::string responder, TraceHop& hop) {
    switch (status) {
    case IP_SUCCESS:               hop.status_ = HopStatus::ECHO_REPLY; break;
    case IP_TTL_EXPIRED_TRANSIT:
    case IP_TIME_EXCEEDED:         hop.status_ = HopStatus::TIME_EXCEEDED; break;
    case IP_DEST_UNREACHABLE:
    case IP_DEST_NET_UNREACHABLE:
    case IP_DEST_HOST_UNREACHABLE:
    case IP_DEST_PROT_UNREACHABLE:
    case IP_DEST_PORT_UNREACHABLE: hop.status_ = HopStatus::UNREACHABLE; break;
    case IP_REQ_TIMED_OUT:         return 0;
    default:                       return status;
    }

    hop.address_         = std::move(responder);
    hop.round_trip_time_ = std::chrono::milliseconds(elapsed);
    return 0;
}

/**
 * @brief Send one IPv4 or IPv6 Echo Request through IP Helper.
 * @param handle Open ICMP handle for the matching address family.
 * @param address Resolved destination.
 * @param timeout Configured reply deadline in milliseconds.
 * @param hop Probe TTL or Hop Limit and output for the response.
 * @return Zero for a completed probe, or the native error.
 */
DWORD ProbeHop(HANDLE handle, const addrinfo& address, DWORD timeout, TraceHop& hop) {
    // The helper fills its own reply header and may append an ICMP error and I/O status block.
    alignas(std::max_align_t) std::array<unsigned char, 512> buffer{};
    std::array<unsigned char, 8>                             payload{};
    IP_OPTION_INFORMATION                                    request;

    // IP Helper also uses a 32-bit options layout, so clear the padding bytes.
    std::memset(&request, 0, sizeof(request));
    request.Ttl = static_cast<UCHAR>(hop.hop_limit_);

    if (address.ai_family == AF_INET) {
        const auto ip = reinterpret_cast<const sockaddr_in*>(address.ai_addr)->sin_addr.s_addr;
        if (IcmpSendEcho(
                handle,
                ip,
                payload.data(),
                static_cast<WORD>(payload.size()),
                &request,
                buffer.data(),
                static_cast<DWORD>(buffer.size()),
                timeout) == 0) {
            return RecordReply(GetLastError(), 0, {}, hop);
        }

        ICMP_ECHO_REPLY reply{};
        std::memcpy(&reply, buffer.data(), sizeof(reply));
        sockaddr_in responder{};
        responder.sin_family      = AF_INET;
        responder.sin_addr.s_addr = reply.Address;
        return RecordReply(
            reply.Status,
            reply.RoundTripTime,
            reply.Address != 0
                ? FormatAddress(reinterpret_cast<const sockaddr*>(&responder), sizeof(responder))
                : std::string{},
            hop);
    }

    // An unspecified source lets the IPv6 stack select a source on the route to the target.
    sockaddr_in6 source{};
    source.sin6_family = AF_INET6;
    auto target        = *reinterpret_cast<const sockaddr_in6*>(address.ai_addr);
    if (Icmp6SendEcho2(
            handle,
            nullptr,
            nullptr,
            nullptr,
            &source,
            &target,
            payload.data(),
            static_cast<WORD>(payload.size()),
            &request,
            buffer.data(),
            static_cast<DWORD>(buffer.size()),
            timeout) == 0) {
        return RecordReply(GetLastError(), 0, {}, hop);
    }

    ICMPV6_ECHO_REPLY reply{};
    std::memcpy(&reply, buffer.data(), sizeof(reply));
    sockaddr_in6 responder{};
    responder.sin6_family   = AF_INET6;
    responder.sin6_scope_id = reply.Address.sin6_scope_id;
    std::memcpy(&responder.sin6_addr, reply.Address.sin6_addr, sizeof(responder.sin6_addr));
    return RecordReply(
        reply.Status,
        reply.RoundTripTime,
        !IN6_IS_ADDR_UNSPECIFIED(&responder.sin6_addr)
            ? FormatAddress(reinterpret_cast<const sockaddr*>(&responder), sizeof(responder))
            : std::string{},
        hop);
}

}  // namespace

/**
 * @brief Open one native ICMP handle and trace the selected Windows address.
 * @param address Resolved IPv4 or IPv6 address.
 * @param options Validated probe bounds and timeout.
 * @param result Output ordered hops and trace status.
 */
void TraceAddress(const addrinfo& address, const TraceOptions& options, TraceResult& result) {
    // Match the handle to the probe API. A successful handle is closed on every exit path.
    const HANDLE handle = address.ai_family == AF_INET ? IcmpCreateFile() : Icmp6CreateFile();
    if (handle == INVALID_HANDLE_VALUE) {
        const auto error     = GetLastError();
        result.status_       = ClassifyError(error);
        result.native_error_ = static_cast<int>(error);
        return;
    }
    const std::unique_ptr<void, decltype(&IcmpCloseHandle)> cleanup(handle, IcmpCloseHandle);

    const auto timeout = static_cast<DWORD>(options.timeout_.count());
    TraceHops(
        options,
        result,
        [&](TraceHop& hop) { return ProbeHop(handle, address, timeout, hop); },
        ClassifyError);
}

}  // namespace XOS::NetIcmpTracer::Detail
