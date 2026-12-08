/**
 * @file port-inspection.cc
 * @brief Resolves macOS port owners through libproc socket descriptors.
 */

#include "process-inventory.h"
#include "../port-inspection.h"

#include <algorithm>
#include <cerrno>
#include <libproc.h>
#include <limits>
#include <netinet/in.h>

namespace XOS::OS::Detail {
namespace {

/**
 * @brief Check whether a socket descriptor is bound to the requested transport and port.
 * @param socket Native libproc socket metadata.
 * @param port Validated local port.
 * @param protocol Validated transport.
 * @return True when the local endpoint matches.
 */
bool Matches(const socket_info& socket, std::uint16_t port, PortProtocol protocol) {
    if (socket.soi_family != AF_INET && socket.soi_family != AF_INET6) {
        return false;
    }
    const auto tcp = protocol == PortProtocol::TCP;
    if (tcp && socket.soi_kind == SOCKINFO_TCP && socket.soi_protocol == IPPROTO_TCP) {
        return ntohs(static_cast<std::uint16_t>(socket.soi_proto.pri_tcp.tcpsi_ini.insi_lport)) ==
               port;
    }
    return !tcp && socket.soi_kind == SOCKINFO_IN && socket.soi_protocol == IPPROTO_UDP &&
           ntohs(static_cast<std::uint16_t>(socket.soi_proto.pri_in.insi_lport)) == port;
}

/**
 * @brief Query one process's file descriptor snapshot and check its sockets.
 * @param pid Process owning the descriptors.
 * @param port Validated local port.
 * @param protocol Validated transport.
 * @param scratch Reused buffer for descriptor inventory.
 * @param complete Set false on access or truncation failures.
 * @return True if one of the process's sockets matches the requested port.
 */
bool OwnsPort(
    pid_t                     pid,
    std::uint16_t             port,
    PortProtocol              protocol,
    std::vector<proc_fdinfo>& scratch,
    bool&                     complete) {
    errno           = 0;
    const auto size = proc_pidinfo(pid, PROC_PIDLISTFDS, 0, nullptr, 0);
    if (size <= 0) {
        if (errno != 0 && errno != ESRCH && errno != ENOENT) {
            complete = false;
        }
        return false;
    }
    if (size > std::numeric_limits<int>::max() / 2) {
        complete = false;
        return false;
    }
    const auto needed = static_cast<std::size_t>(size) / sizeof(proc_fdinfo) + 32;
    if (scratch.size() < needed) {
        scratch.resize(needed);
    }
    const auto capacity = static_cast<int>(scratch.size() * sizeof(proc_fdinfo));
    errno               = 0;
    const auto bytes    = proc_pidinfo(pid, PROC_PIDLISTFDS, 0, scratch.data(), capacity);
    if (bytes <= 0) {
        if (errno != 0 && errno != ESRCH && errno != ENOENT) {
            complete = false;
        }
        return false;
    }
    complete &= bytes < capacity;
    for (std::size_t index = 0; index < static_cast<std::size_t>(bytes) / sizeof(proc_fdinfo);
         ++index) {
        const auto& fd = scratch[index];
        if (fd.proc_fdtype != PROX_FDTYPE_SOCKET) {
            continue;
        }
        socket_fdinfo socket{};
        errno = 0;
        if (proc_pidfdinfo(pid, fd.proc_fd, PROC_PIDFDSOCKETINFO, &socket, sizeof(socket)) ==
            sizeof(socket)) {
            if (Matches(socket.psi, port, protocol)) {
                return true;
            }
        } else if (errno == EACCES || errno == EPERM) {
            complete = false;
        }
    }
    return false;
}

}  // namespace

/**
 * @brief Probe the local port and attribute occupied sockets to visible macOS processes.
 * @param port Validated nonzero local port.
 * @param protocol Validated transport.
 * @param includeOwners Whether to inspect process descriptors.
 * @return An occupancy snapshot or the native probe error.
 */
Result<PortUsage> InspectNativePort(std::uint16_t port, PortProtocol protocol, bool includeOwners) {
    const auto probe      = ProbePort(port, protocol);
    const bool restricted = !probe && (probe.GetError() == std::errc::permission_denied ||
                                       probe.GetError() == std::errc::operation_not_permitted);
    if (!probe && !(restricted && includeOwners)) {
        return Result<PortUsage>::Failure(probe.GetError());
    }
    PortUsage usage;
    usage.occupied_        = probe && probe.GetValue();
    usage.owners_complete_ = !usage.occupied_;
    if ((usage.occupied_ || restricted) && includeOwners) {
        const auto pids = ListMacPids();
        if (pids) {
            std::vector<proc_fdinfo> scratch;
            bool                     complete = true;
            for (const auto pid : pids.GetValue()) {
                if (OwnsPort(pid, port, protocol, scratch, complete)) {
                    usage.process_ids_.push_back(pid);
                }
            }
            std::ranges::sort(usage.process_ids_);
            usage.occupied_ |= !usage.process_ids_.empty();
            usage.owners_complete_ = !restricted && complete && !usage.process_ids_.empty();
        }
    }
    if (restricted && !usage.occupied_) {
        return Result<PortUsage>::Failure(probe.GetError());
    }
    return Result<PortUsage>::Success(std::move(usage));
}

}  // namespace XOS::OS::Detail
