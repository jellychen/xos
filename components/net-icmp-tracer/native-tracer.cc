/**
 * @file native-tracer.cc
 * @brief Resolves and formats addresses for native ICMP probes.
 */

#include "native-tracer.h"

#include <array>
#include <memory>

namespace XOS::NetIcmpTracer::Detail {
namespace {

/**
 * @brief Check whether a resolved endpoint can be probed as unicast.
 * @param address Resolver entry containing a socket address.
 * @return True for a native IPv4 or IPv6 unicast destination.
 */
bool IsUnicast(const addrinfo& address) {
    if (address.ai_family == AF_INET && address.ai_addrlen >= sizeof(sockaddr_in)) {
        // Exclude unspecified, broadcast and multicast destinations from a single-host trace.
        const auto ip =
            ntohl(reinterpret_cast<const sockaddr_in*>(address.ai_addr)->sin_addr.s_addr);
        return ip != INADDR_ANY && ip != INADDR_BROADCAST && (ip >> 28) != 0xe;
    }
    if (address.ai_family == AF_INET6 && address.ai_addrlen >= sizeof(sockaddr_in6)) {
        // IPv4-mapped addresses need an IPv4 socket and are not native IPv6 destinations.
        const auto& ip = reinterpret_cast<const sockaddr_in6*>(address.ai_addr)->sin6_addr;
        return !IN6_IS_ADDR_UNSPECIFIED(&ip) && !IN6_IS_ADDR_MULTICAST(&ip) &&
               !IN6_IS_ADDR_V4MAPPED(&ip);
    }
    return false;
}

}  // namespace

/**
 * @brief Convert a socket address to numeric text, preserving IPv6 scope when present.
 * @param address Address supplied by the resolver or by the reply socket.
 * @param length Size of the address in bytes.
 * @return Numeric IP address, or an empty string on formatting failure.
 */
std::string FormatAddress(const sockaddr* address, socklen_t length) {
    // A numeric lookup keeps blocking name service out of the per-hop deadline.
    std::array<char, NI_MAXHOST> text{};
    if (getnameinfo(address, length, text.data(), text.size(), nullptr, 0, NI_NUMERICHOST) != 0) {
        return {};
    }
    return text.data();
}

/**
 * @brief Resolve and trace the first address that can start probing.
 * @param destination NUL-terminated hostname or IP address.
 * @param options Validated probe bounds and address family.
 * @return The selected address and result, or an error encountered during selection.
 */
TraceResult TraceNative(const std::string& destination, const TraceOptions& options) {
    TraceResult result;
#if defined(_WIN32)
    // Keep Winsock initialized until address resolution, probing and cleanup finish.
    WSADATA data{};
    if (const int error = WSAStartup(MAKEWORD(2, 2), &data); error != 0) {
        result.status_ =
            error == WSAVERNOTSUPPORTED ? TraceStatus::UNSUPPORTED : TraceStatus::SYSTEM_ERROR;
        result.native_error_ = error;
        return result;
    }
    const auto cleanupWinsock = [](WSADATA*) { WSACleanup(); };
    const std::unique_ptr<WSADATA, decltype(cleanupWinsock)> winsock(&data, cleanupWinsock);
#endif

    // A datagram hint avoids duplicate addresses for every transport protocol.
    addrinfo hints{};
    hints.ai_family   = AF_UNSPEC;
    hints.ai_socktype = SOCK_DGRAM;
    if (options.family_ == AddressFamily::IPV4) {
        hints.ai_family = AF_INET;
    } else if (options.family_ == AddressFamily::IPV6) {
        hints.ai_family = AF_INET6;
    }

    // The resolver list owns the address storage throughout each backend call.
    addrinfo* addresses = nullptr;
    if (const int error = getaddrinfo(destination.c_str(), nullptr, &hints, &addresses);
        error != 0) {
        result.status_       = TraceStatus::RESOLUTION_FAILED;
        result.native_error_ = error;
        return result;
    }
    const std::unique_ptr<addrinfo, decltype(&freeaddrinfo)> entries(addresses, freeaddrinfo);
    result.status_ = TraceStatus::RESOLUTION_FAILED;

    for (const auto* entry = entries.get(); entry != nullptr; entry = entry->ai_next) {
        if (!IsUnicast(*entry)) {
            continue;
        }

        TraceResult attempt;
        attempt.destination_ =
            FormatAddress(entry->ai_addr, static_cast<socklen_t>(entry->ai_addrlen));
        if (attempt.destination_.empty()) {
            continue;
        }
        TraceAddress(*entry, options, attempt);

        // Keep one address for the entire route once any hop has been recorded.
        if (!attempt.hops_.empty() || attempt.status_ == TraceStatus::SYSTEM_ERROR) {
            return attempt;
        }
        if (result.status_ == TraceStatus::RESOLUTION_FAILED ||
            result.status_ == TraceStatus::UNSUPPORTED) {
            result = std::move(attempt);
        }
    }
    return result;
}

}  // namespace XOS::NetIcmpTracer::Detail
