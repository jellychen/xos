/**
 * @file interface.h
 * @brief Native network interface and endpoint representation.
 */

#ifndef XOS_LANHELLO_INTERFACE_H
#define XOS_LANHELLO_INTERFACE_H

/*
 * Cygwin and MSYS expose the POSIX socket ABI even when Windows macros are also present.
 */
#if defined(_WIN32) && !defined(__CYGWIN__) && !defined(__MSYS__)
#define XOS_LANHELLO_WINSOCK
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0602
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <netinet/in.h>
#include <sys/socket.h>
#endif

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace XOS::LanHello::Detail {

/**
 * @brief Describes an address and its multicast interface.
 */
struct Interface {
    /**
     * @brief Local interface index used for IPv6 multicast and link-local addressing.
     */
    unsigned index_ = 0;

    /**
     * @brief Active IPv4 or IPv6 local address in network byte order.
     */
    sockaddr_storage address_{};
};

/**
 * @brief Check whether the OS exposes the interface enumeration used by this build.
 * @return False when the required system interfaces are unavailable.
 */
[[nodiscard]] bool HasInterfaceEnumeration() noexcept;

/**
 * @brief Enumerate active multicast-capable addresses, one per family and link.
 * @return Interfaces ordered by family, index and preferred address.
 * @throws std::system_error If interface enumeration fails.
 */
[[nodiscard]] std::vector<Interface> GetInterfaces();

/**
 * @brief Read the current interface inventory without discarding a working transport on failure.
 * @param hasTransport Whether an existing multicast socket can keep running.
 * @return New inventory, or no update when a working transport can continue.
 * @throws std::system_error If enumeration fails and no transport is available.
 */
[[nodiscard]] std::optional<std::vector<Interface>> ReadInterfaceUpdate(bool hasTransport);

/**
 * @brief Compare interface snapshots for transport replacement.
 * @param left First snapshot.
 * @param right Second snapshot.
 * @return True if both contain the same addresses in the same order.
 */
[[nodiscard]] bool SameInterfaces(
    const std::vector<Interface>& left,
    const std::vector<Interface>& right) noexcept;

/**
 * @brief Format a DNS address record for use by the caller.
 * @param bytes Four or sixteen address bytes in network order.
 * @param scope Receiver-local interface index for an IPv6 link-local address.
 * @return Numeric address, or empty when the address is unusable.
 */
[[nodiscard]] std::string FormatAddress(std::string_view bytes, unsigned scope);

}  // namespace XOS::LanHello::Detail

#endif  // XOS_LANHELLO_INTERFACE_H
