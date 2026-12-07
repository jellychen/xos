/**
 * @file port-inspection.cc
 * @brief Queries native Windows TCP and UDP endpoint ownership.
 */

#include "../port-inspection.h"
#include "../detail/result.h"

#include <common/functional/scope-exit.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>

namespace XOS::OS::Detail {
namespace {

/**
 * @brief Keeps one Winsock reference alive while fallback bind probes are available.
 */
class Winsock {
public:

    /**
     * @brief Initialize the WinSock 2.2 socket API.
     */
    Winsock() noexcept {
        WSADATA data{};
        error_ = WSAStartup(MAKEWORD(2, 2), &data);
    }

    /**
     * @brief Release the library's own Winsock reference.
     */
    ~Winsock() {
        if (!error_) {
            WSACleanup();
        }
    }

    /**
     * @brief Return the recorded Winsock startup error, or zero on success.
     * @return WinSock error code.
     */
    int Error() const noexcept {
        return error_;
    }

private:

    /**
     * @brief Status returned by the one-time Winsock initialization.
     */
    int error_;
};

/**
 * @brief Try an IPv4 or IPv6 exclusive wildcard bind.
 * @param family Address family to check independently.
 * @param port Validated local port.
 * @param protocol Validated transport.
 * @return A port conflict, a successful bind, or a native error.
 */
Result<bool> ProbeFamily(int family, std::uint16_t port, PortProtocol protocol) {
    const auto type   = protocol == PortProtocol::TCP ? SOCK_STREAM : SOCK_DGRAM;
    const auto handle = WSASocketW(family, type, 0, nullptr, 0, WSA_FLAG_NO_HANDLE_INHERIT);
    if (handle == INVALID_SOCKET) {
        const auto error = WSAGetLastError();
        if (error == WSAEAFNOSUPPORT || error == WSAEPROTONOSUPPORT) {
            return Unsupported<bool>();
        }
        return Result<bool>::Failure({error, std::system_category()});
    }
    const XOS::Common::ScopeExit closeSocket([&]() noexcept { closesocket(handle); });
    const int                    only = 1;
    const auto                   data = reinterpret_cast<const char*>(&only);
    if (setsockopt(handle, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, data, sizeof(only)) == SOCKET_ERROR) {
        return Result<bool>::Failure({WSAGetLastError(), std::system_category()});
    }
    int status;
    if (family == AF_INET6) {
        if (setsockopt(handle, IPPROTO_IPV6, IPV6_V6ONLY, data, sizeof(only)) == SOCKET_ERROR) {
            return Result<bool>::Failure({WSAGetLastError(), std::system_category()});
        }
        sockaddr_in6 address{};
        address.sin6_family = AF_INET6;
        address.sin6_port   = htons(port);
        status = bind(handle, reinterpret_cast<const sockaddr*>(&address), sizeof(address));
    } else {
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_port   = htons(port);
        status = bind(handle, reinterpret_cast<const sockaddr*>(&address), sizeof(address));
    }
    if (status == 0) {
        return Result<bool>::Success(false);
    }
    const auto error = WSAGetLastError();
    return error == WSAEADDRINUSE ? Result<bool>::Success(true)
                                  : Result<bool>::Failure({error, std::system_category()});
}

/**
 * @brief Read a variable-sized IPv4 or IPv6 IP Helper table.
 * @tparam Table Native table header type carrying the row count and array.
 * @tparam Query Callable following the GetExtended*Table buffer contract.
 * @param query Native query with the family and table class already selected.
 * @param port Local port in host byte order.
 * @param includeOwners Whether to capture matching PIDs.
 * @param usage Aggregated snapshot across both families.
 * @param missingOwner Set true for a matching endpoint without a PID.
 * @return True when the table was read and validated.
 */
template <class Table, class Query>
bool ReadTable(
    Query         query,
    std::uint16_t port,
    bool          includeOwners,
    PortUsage&    usage,
    bool&         missingOwner) {
    DWORD size = 0;
    if (query(nullptr, &size) != ERROR_INSUFFICIENT_BUFFER) {
        return false;
    }
    std::vector<std::byte> buffer;
    for (int attempt = 0; attempt < 4 && size <= 64 * 1024 * 1024; ++attempt) {
        buffer.resize(size);
        const auto status = query(buffer.data(), &size);
        if (status == ERROR_INSUFFICIENT_BUFFER) {
            continue;
        }
        using Row              = std::remove_extent_t<decltype(Table::table)>;
        constexpr auto kOffset = offsetof(Table, table);
        if (status != NO_ERROR || buffer.size() < kOffset) {
            return false;
        }
        DWORD count = 0;
        std::memcpy(&count, buffer.data(), sizeof(count));
        if (count > (buffer.size() - kOffset) / sizeof(Row)) {
            return false;
        }
        for (DWORD index = 0; index < count; ++index) {
            Row row;
            std::memcpy(&row, buffer.data() + kOffset + index * sizeof(Row), sizeof(Row));
            if (ntohs(static_cast<std::uint16_t>(row.dwLocalPort)) != port) {
                continue;
            }
            usage.occupied_ = true;
            if (!includeOwners) {
                return true;
            }
            if (row.dwOwningPid) {
                usage.process_ids_.push_back(row.dwOwningPid);
            } else {
                missingOwner = true;
            }
        }
        return true;
    }
    return false;
}

}  // namespace

/**
 * @brief Probe whether either Windows address family reports an exclusive bind conflict.
 * @param port Validated nonzero local port.
 * @param protocol Validated transport.
 * @return Occupancy or the native failure that prevented the probe.
 */
Result<bool> ProbePort(std::uint16_t port, PortProtocol protocol) {
    static const Winsock sockets;
    if (sockets.Error()) {
        return Result<bool>::Failure({sockets.Error(), std::system_category()});
    }
    std::error_code error;
    bool            checked = false;
    for (const auto family : std::array{AF_INET, AF_INET6}) {
        const auto result = ProbeFamily(family, port, protocol);
        if (result && result.GetValue()) {
            return result;
        }
        checked |= static_cast<bool>(result);
        if (!result && !IsUnsupported(result.GetError()) && !error) {
            error = result.GetError();
        }
    }
    if (error) {
        return Result<bool>::Failure(error);
    }
    return checked ? Result<bool>::Success(false) : Unsupported<bool>();
}

/**
 * @brief Inspect Windows IP Helper endpoint snapshots and fall back to a bind probe.
 * @param port Validated nonzero local port.
 * @param protocol Validated transport.
 * @param includeOwners Whether PID output is requested.
 * @return The occupancy and ownership snapshot, or an error.
 */
Result<PortUsage> InspectNativePort(std::uint16_t port, PortProtocol protocol, bool includeOwners) {
    PortUsage usage;
    bool      missingOwner = false;
    bool      ipv4;
    bool      ipv6;
    if (protocol == PortProtocol::TCP) {
        ipv4 = ReadTable<MIB_TCPTABLE_OWNER_PID>(
            [](void* data, DWORD* size) {
                return GetExtendedTcpTable(data, size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_ALL, 0);
            },
            port,
            includeOwners,
            usage,
            missingOwner);
        ipv6 = ReadTable<MIB_TCP6TABLE_OWNER_PID>(
            [](void* data, DWORD* size) {
                return GetExtendedTcpTable(data, size, FALSE, AF_INET6, TCP_TABLE_OWNER_PID_ALL, 0);
            },
            port,
            includeOwners,
            usage,
            missingOwner);
    } else {
        ipv4 = ReadTable<MIB_UDPTABLE_OWNER_PID>(
            [](void* data, DWORD* size) {
                return GetExtendedUdpTable(data, size, FALSE, AF_INET, UDP_TABLE_OWNER_PID, 0);
            },
            port,
            includeOwners,
            usage,
            missingOwner);
        ipv6 = ReadTable<MIB_UDP6TABLE_OWNER_PID>(
            [](void* data, DWORD* size) {
                return GetExtendedUdpTable(data, size, FALSE, AF_INET6, UDP_TABLE_OWNER_PID, 0);
            },
            port,
            includeOwners,
            usage,
            missingOwner);
    }
    if (!usage.occupied_) {
        const auto probe = ProbePort(port, protocol);
        if (!probe) {
            return Result<PortUsage>::Failure(probe.GetError());
        }
        usage.occupied_ = probe.GetValue();
    }
    std::ranges::sort(usage.process_ids_);
    usage.process_ids_.erase(
        std::unique(usage.process_ids_.begin(), usage.process_ids_.end()),
        usage.process_ids_.end());
    usage.owners_complete_ =
        !usage.occupied_ || (ipv4 && ipv6 && !missingOwner && !usage.process_ids_.empty());
    return Result<PortUsage>::Success(std::move(usage));
}

}  // namespace XOS::OS::Detail
