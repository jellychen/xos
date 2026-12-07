/**
 * @file backend/address.h
 * @brief Wraps a socket address in platform-private storage.
 */

#ifndef XOS_LINK_PROBE_BACKEND_ADDRESS_H
#define XOS_LINK_PROBE_BACKEND_ADDRESS_H

#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <netinet/in.h>
#include <sys/socket.h>
#endif

namespace XOS::LinkProbe::Detail {

#if defined(_WIN32)
using AddressSize = int;
#else
using AddressSize = socklen_t;
#endif

/**
 * @brief Stores an IPv4 or IPv6 address with the size required by the socket ABI.
 */
struct Address {
    /**
     * @brief Native address storage, including the port and IPv6 scope.
     */
    sockaddr_storage storage_{};
    /**
     * @brief Number of native bytes in use.
     */
    AddressSize size_ = sizeof(storage_);

    /**
     * @brief Access the native ABI representation.
     * @return Borrowed address storage for socket calls.
     */
    [[nodiscard]] sockaddr* Data() noexcept {
        return reinterpret_cast<sockaddr*>(&storage_);
    }

    /**
     * @brief Access the native ABI representation.
     * @return Borrowed address storage for read-only socket calls.
     */
    [[nodiscard]] const sockaddr* Data() const noexcept {
        return reinterpret_cast<const sockaddr*>(&storage_);
    }

    /**
     * @brief Inspect the IP version selected for this address.
     * @return The native address family.
     */
    [[nodiscard]] int GetFamily() const noexcept {
        return storage_.ss_family;
    }

    /**
     * @brief Validate the native family and length before reading address-specific fields.
     * @return True when storage holds a complete IPv4 or IPv6 endpoint.
     */
    [[nodiscard]] bool IsIp() const noexcept {
        if (size_ > static_cast<AddressSize>(sizeof(storage_))) {
            return false;
        }
        if (GetFamily() == AF_INET) {
            return size_ >= static_cast<AddressSize>(sizeof(sockaddr_in));
        }
        return GetFamily() == AF_INET6 && size_ >= static_cast<AddressSize>(sizeof(sockaddr_in6));
    }
};

}  // namespace XOS::LinkProbe::Detail

#endif  // XOS_LINK_PROBE_BACKEND_ADDRESS_H
