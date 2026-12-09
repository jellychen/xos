/**
 * @file address.cc
 * @brief Implements portable IPv4 and IPv6 endpoint conversion.
 */

#include "../stream-transport.h"

#include <cstring>

namespace XOS::Comet::Detail {

/**
 * @brief Read a socket port.
 * @param address IPv4 or IPv6 address.
 * @return Port.
 */
std::uint16_t Port(const sockaddr* address) noexcept {
    if (address->sa_family == AF_INET) {
        return ntohs(reinterpret_cast<const sockaddr_in*>(address)->sin_port);
    }
    if (address->sa_family == AF_INET6) {
        return ntohs(reinterpret_cast<const sockaddr_in6*>(address)->sin6_port);
    }
    return 0;
}

/**
 * @brief Parse a numeric endpoint without DNS.
 * @param host Null-terminated literal.
 * @param port Port in host byte order.
 * @param address Destination storage.
 * @return True for an IPv4 or IPv6 literal.
 */
bool ParseAddress(const char* host, std::uint16_t port, sockaddr_storage& address) noexcept {
    sockaddr_in ipv4{};
    if (uv_ip4_addr(host, port, &ipv4) == 0) {
        std::memcpy(&address, &ipv4, sizeof(ipv4));
        return true;
    }
    sockaddr_in6 ipv6{};
    if (uv_ip6_addr(host, port, &ipv6) == 0) {
        std::memcpy(&address, &ipv6, sizeof(ipv6));
        return true;
    }
    return false;
}

}  // namespace XOS::Comet::Detail
