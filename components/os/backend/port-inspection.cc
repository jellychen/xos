/**
 * @file port-inspection.cc
 * @brief Dispatches local port inspection and provides a portable POSIX bind probe.
 */

#include "port-inspection.h"
#include "detail/result.h"

#if defined(NXR_OS_HAS_POSIX) || defined(NXR_OS_HAS_WINDOWS_CRT)
#include <array>
#include <mutex>
#endif

#ifdef NXR_OS_HAS_POSIX
#include "common/functional/scope-exit.h"

#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#include <fcntl.h>
#endif

#ifdef NXR_OS_HAS_LOCAL_PORT_OWNERS
#include <algorithm>
#include <charconv>
#include <dirent.h>
#include <string_view>
#endif

namespace XOS::OS::Detail {
#ifdef NXR_OS_HAS_POSIX
namespace {

/**
 * @brief Try an exclusive bind for one IPv4 or IPv6 wildcard address.
 * @param family Address family to probe.
 * @param port Validated port in host byte order.
 * @param protocol Validated transport.
 * @return Occupied, available, or a native error for this family.
 */
Result<bool> ProbeFamily(int family, std::uint16_t port, PortProtocol protocol) {
    int type = protocol == PortProtocol::TCP ? SOCK_STREAM : SOCK_DGRAM;
#ifdef SOCK_CLOEXEC
    type |= SOCK_CLOEXEC;
#endif
    const auto descriptor = socket(family, type, 0);
    if (descriptor < 0) {
        if (errno == EAFNOSUPPORT || errno == EPROTONOSUPPORT) {
            return Unsupported<bool>();
        }
        return Result<bool>::Failure(ErrnoError());
    }
    const XOS::Common::ScopeExit closeSocket([&]() noexcept { close(descriptor); });
#ifndef SOCK_CLOEXEC
    if (fcntl(descriptor, F_SETFD, FD_CLOEXEC) == -1) {
        return Result<bool>::Failure(ErrnoError());
    }
#endif
    int status;
    if (family == AF_INET6) {
        // Probe IPv6 independently of the IPv4 socket.
        const int only = 1;
        if (setsockopt(descriptor, IPPROTO_IPV6, IPV6_V6ONLY, &only, sizeof(only)) != 0) {
            return Result<bool>::Failure(ErrnoError());
        }
        sockaddr_in6 address{};
        address.sin6_family = AF_INET6;
        address.sin6_port   = htons(port);
        status = bind(descriptor, reinterpret_cast<const sockaddr*>(&address), sizeof(address));
    } else {
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_port   = htons(port);
        status = bind(descriptor, reinterpret_cast<const sockaddr*>(&address), sizeof(address));
    }
    if (status == 0) {
        return Result<bool>::Success(false);
    }
    return errno == EADDRINUSE ? Result<bool>::Success(true) : Result<bool>::Failure(ErrnoError());
}

}  // namespace

/**
 * @brief Check both IP families with empty, short-lived socket binds.
 * @param port Validated nonzero local port.
 * @param protocol Validated transport.
 * @return Occupancy or the error that prevented a complete probe.
 */
Result<bool> ProbePort(std::uint16_t port, PortProtocol protocol) {
    std::error_code firstError;
    bool            checked = false;
    for (const auto family : std::array{AF_INET, AF_INET6}) {
        const auto result = ProbeFamily(family, port, protocol);
        if (result && result.GetValue()) {
            return result;
        }
        checked |= static_cast<bool>(result);
        if (!result && !IsUnsupported(result.GetError()) && !firstError) {
            firstError = result.GetError();
        }
    }
    if (firstError) {
        return Result<bool>::Failure(firstError);
    }
    return checked ? Result<bool>::Success(false) : Unsupported<bool>();
}
#elif !defined(NXR_OS_HAS_WINDOWS_CRT)
/**
 * @brief Report that local socket inspection is unavailable in this runtime.
 * @return Unsupported.
 */
Result<bool> ProbePort(std::uint16_t, PortProtocol) {
    return Unsupported<bool>();
}
#endif

#ifndef NXR_OS_HAS_PORT_OWNERS
/**
 * @brief Report available occupancy where the OS has no ownership provider.
 * @param port Validated nonzero local port.
 * @param protocol Validated transport.
 * @return Occupancy with absent owner data, or the native probe error.
 */
Result<PortUsage> InspectNativePort(std::uint16_t port, PortProtocol protocol, bool) {
    const auto occupied = ProbePort(port, protocol);
    if (!occupied) {
        return Result<PortUsage>::Failure(occupied.GetError());
    }
    return Result<PortUsage>::Success({occupied.GetValue(), {}, !occupied.GetValue()});
}
#endif

}  // namespace XOS::OS::Detail

namespace XOS::OS {
namespace {

#ifdef NXR_OS_HAS_LOCAL_PORT_OWNERS
/**
 * @brief Match a local IP endpoint without modifying or taking ownership of the descriptor.
 * @param descriptor Borrowed descriptor in the calling process.
 * @param port Local port in network byte order.
 * @param protocol Requested transport.
 * @return True for a matching IPv4 or IPv6 socket of the requested transport.
 */
bool MatchesSocket(int descriptor, std::uint16_t port, PortProtocol protocol) {
    sockaddr_storage address{};
    socklen_t        size = sizeof(address);
    if (getsockname(descriptor, reinterpret_cast<sockaddr*>(&address), &size) != 0) {
        return false;
    }
    if (address.ss_family == AF_INET && size >= sizeof(sockaddr_in)) {
        if (reinterpret_cast<const sockaddr_in*>(&address)->sin_port != port) {
            return false;
        }
    } else if (address.ss_family == AF_INET6 && size >= sizeof(sockaddr_in6)) {
        if (reinterpret_cast<const sockaddr_in6*>(&address)->sin6_port != port) {
            return false;
        }
    } else {
        return false;
    }

    int type = 0;
    size     = sizeof(type);
#ifdef SO_PROTOCOL
    const int expected = protocol == PortProtocol::TCP ? IPPROTO_TCP : IPPROTO_UDP;
    return getsockopt(descriptor, SOL_SOCKET, SO_PROTOCOL, &type, &size) == 0 && type == expected;
#else
    const int expected = protocol == PortProtocol::TCP ? SOCK_STREAM : SOCK_DGRAM;
    return getsockopt(descriptor, SOL_SOCKET, SO_TYPE, &type, &size) == 0 && type == expected;
#endif
}

/**
 * @brief Look for a socket belonging to this app when system socket tables are restricted.
 * @param port Local port in host byte order.
 * @param protocol Requested transport.
 * @return True only for an observed socket belonging to this process.
 */
bool OwnsPort(std::uint16_t port, PortProtocol protocol) {
#ifdef __APPLE__
    constexpr auto kDescriptors = "/dev/fd";
#else
    constexpr auto kDescriptors = "/proc/self/fd";
#endif
    const auto networkPort = htons(port);
    if (auto* directory = opendir(kDescriptors)) {
        const Common::ScopeExit closeDirectory([&]() noexcept { closedir(directory); });
        while (const auto* entry = readdir(directory)) {
            const std::string_view name(entry->d_name);
            int                    descriptor = 0;
            const auto parsed = std::from_chars(name.data(), name.data() + name.size(), descriptor);
            if (parsed.ec == std::errc{} && parsed.ptr == name.data() + name.size() &&
                descriptor >= 0 && MatchesSocket(descriptor, networkPort, protocol)) {
                return true;
            }
        }
        return false;
    }

    /*
     * Some app sandboxes also deny the descriptor directory. Bound the cost even when the
     * process has a very high descriptor limit. These observations are always partial.
     */
    const auto limit = std::min(1024L, sysconf(_SC_OPEN_MAX));
    for (int descriptor = 0; descriptor < limit; ++descriptor) {
        if (MatchesSocket(descriptor, networkPort, protocol)) {
            return true;
        }
    }
    return false;
}
#endif

/**
 * @brief Check common port arguments before dispatch.
 * @param port Local port in host byte order.
 * @param protocol Transport to query.
 * @return True for a nonzero port and an enumerated transport.
 */
bool IsValidPort(int port, PortProtocol protocol) noexcept {
    return port > 0 && port <= UINT16_MAX &&
           (protocol == PortProtocol::TCP || protocol == PortProtocol::UDP);
}

/**
 * @brief Inspect a port without observing a temporary bind from another query in this process.
 * @param port Validated local port in host byte order.
 * @param protocol Validated transport.
 * @param includeOwners Whether to look up the owning processes.
 * @return Native occupancy and optional attribution.
 */
Result<PortUsage> InspectPort(std::uint16_t port, PortProtocol protocol, bool includeOwners) {
#if defined(NXR_OS_HAS_POSIX) || defined(NXR_OS_HAS_WINDOWS_CRT)
    // The lock covers both socket snapshots and bind probes. A snapshot can see a probe's socket.
    static std::array<std::mutex, 128> locks;
    const auto            key = static_cast<unsigned>(port) * 2 + (protocol == PortProtocol::UDP);
    const std::lock_guard lock(locks[key % locks.size()]);
#endif
    auto usage = Detail::InspectNativePort(port, protocol, includeOwners);
#ifdef NXR_OS_HAS_LOCAL_PORT_OWNERS
    if (includeOwners && usage && usage.GetValue().occupied_ &&
        !usage.GetValue().owners_complete_) {
        auto&      owners   = usage.GetValue().process_ids_;
        const auto pid      = getpid();
        const auto position = std::ranges::lower_bound(owners, pid);
        if ((position == owners.end() || *position != pid) && OwnsPort(port, protocol)) {
            owners.insert(position, pid);
        }
    }
#endif
    return usage;
}

}  // namespace

/**
 * @brief Check local port use without walking process descriptors.
 * @param port Local port in host byte order.
 * @param protocol Transport to query.
 * @return Occupancy or a native error.
 */
Result<bool> IsPortOccupied(int port, PortProtocol protocol) {
    if (!IsValidPort(port, protocol)) {
        return Result<bool>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    const auto usage = InspectPort(static_cast<std::uint16_t>(port), protocol, false);
    return usage ? Result<bool>::Success(usage.GetValue().occupied_)
                 : Result<bool>::Failure(usage.GetError());
}

/**
 * @brief Read local port occupancy and owner process IDs.
 * @param port Local port in host byte order.
 * @param protocol Transport to query.
 * @return A snapshot or a native error.
 */
Result<PortUsage> GetPortUsage(int port, PortProtocol protocol) {
    if (!IsValidPort(port, protocol)) {
        return Result<PortUsage>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    return InspectPort(static_cast<std::uint16_t>(port), protocol, true);
}

}  // namespace XOS::OS
