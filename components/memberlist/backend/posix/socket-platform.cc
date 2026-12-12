/**
 * @file socket-platform.cc
 * @brief POSIX socket initialization, nonblocking I/O and interface selection.
 */

#include "../socket-platform.h"

#include <cerrno>
#include <cstring>
#include <fcntl.h>

/*
 * Android introduced getifaddrs at API 24. Older SDKs can still bind an
 * explicit interface and accept a configured advertisement address.
 */
#if __has_include(<ifaddrs.h>) && __has_include(<net/if.h>) && \
    (!defined(__ANDROID__) || __ANDROID_API__ >= 24)
#define XOS_MEMBERLIST_HAS_IFADDRS 1
#include <ifaddrs.h>
#include <net/if.h>
#endif

namespace XOS::Memberlist::Detail {

/**
 * @brief Provides the initialization step for a POSIX socket backend.
 * @return Zero because POSIX requires no socket subsystem startup.
 */
std::error_code StartSockets() {
    return {};
}

/**
 * @brief Releases an open file descriptor.
 * @param handle Native socket.
 */
void CloseSocket(SocketHandle handle) noexcept {
    close(handle);
}

/**
 * @brief Sets nonblocking mode and per-socket SIGPIPE policy.
 * @param handle Native socket.
 * @return True if future I/O will not block.
 */
bool MakeNonBlocking(SocketHandle handle) {
    const int flags = fcntl(handle, F_GETFL, 0);
    if (flags < 0 || fcntl(handle, F_SETFL, flags | O_NONBLOCK) < 0) {
        return false;
    }
#if defined(SO_NOSIGPIPE)
    // Darwin and some BSDs use a socket option instead of MSG_NOSIGNAL.
    const int enable = 1;
    if (setsockopt(handle, SOL_SOCKET, SO_NOSIGPIPE, &enable, sizeof(enable)) != 0) {
        return false;
    }
#endif
    return true;
}

/**
 * @brief Reads the thread-local POSIX socket error.
 * @return Error in the generic errno category.
 */
std::error_code SocketError() {
    return {errno, std::generic_category()};
}

/**
 * @brief Classifies retryable POSIX socket errors.
 * @param error Last errno-based error.
 * @return True for pending operations or calls interrupted by a signal.
 */
bool IsPending(const std::error_code& error) {
    return error == std::errc::operation_would_block ||
           error == std::errc::resource_unavailable_try_again ||
           error == std::errc::operation_in_progress || error == std::errc::interrupted ||
           error == std::errc::connection_already_in_progress;
}

/**
 * @brief Finds an active interface to advertise when listening on all interfaces.
 * @param size Address family size in bytes.
 * @return First usable interface IP, with loopback as fallback.
 */
Address FindLocalAddress(std::uint8_t size) {
    Address result = Address::Parse(size == 4 ? "127.0.0.1" : "::1", 0);
#if defined(XOS_MEMBERLIST_HAS_IFADDRS)
    ifaddrs* interfaces = nullptr;
    if (getifaddrs(&interfaces) != 0) {
        return result;
    }

    // Skip link-local IPv6 because the memberlist wire format has no zone ID.
    for (const ifaddrs* item = interfaces; item != nullptr; item = item->ifa_next) {
        if (!item->ifa_addr || (item->ifa_flags & IFF_UP) == 0 ||
            (item->ifa_flags & IFF_LOOPBACK) != 0) {
            continue;
        }
        if (size == 4 && item->ifa_addr->sa_family == AF_INET) {
            const auto* address = reinterpret_cast<const sockaddr_in*>(item->ifa_addr);
            std::memcpy(result.ip_.data(), &address->sin_addr, 4);
            break;
        }
        if (size == 16 && item->ifa_addr->sa_family == AF_INET6) {
            const auto* address = reinterpret_cast<const sockaddr_in6*>(item->ifa_addr);
            if (!IN6_IS_ADDR_LINKLOCAL(&address->sin6_addr)) {
                std::memcpy(result.ip_.data(), &address->sin6_addr, 16);
                break;
            }
        }
    }
    freeifaddrs(interfaces);
#endif
    return result;
}

}
