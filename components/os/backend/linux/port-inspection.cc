/**
 * @file port-inspection.cc
 * @brief Matches Linux local socket table entries to owning process descriptors.
 */

#include "procfs.h"
#include "socket-diagnostics.h"
#include "../port-inspection.h"
#include "../detail/result.h"

#include "common/functional/scope-exit.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <dirent.h>
#include <fstream>
#include <unordered_set>
#include <unistd.h>

namespace XOS::OS::Detail {
namespace {

/**
 * @brief Record the occupied socket inodes and whether their ownership can be resolved.
 */
struct SocketMatches {
    /**
     * @brief Nonzero matching inodes and whether any kernel socket had no inode.
     */
    std::unordered_set<std::uint64_t> inodes_;
    bool                              kernel_socket_ = false;

    /**
     * @brief Number of procfs protocol tables read successfully.
     */
    unsigned readable_tables_ = 0;
};

/**
 * @brief Read one procfs socket table, retaining only rows for the requested local port.
 * @param table Native protocol table for the calling thread.
 * @param legacyTable Fallback for kernels without the thread-self procfs entry.
 * @param port Local port in host byte order.
 * @param includeOwners Whether to parse the matching rows' inodes.
 * @param matches Result shared with the other address family.
 */
void ReadSocketTable(
    const char*    table,
    const char*    legacyTable,
    std::uint16_t  port,
    bool           includeOwners,
    SocketMatches& matches) {
    std::ifstream file(table);
    if (!file.is_open() && access("/proc/thread-self", F_OK) != 0 && errno == ENOENT) {
        file.open(legacyTable);
    }
    std::string line;
    if (!std::getline(file, line)) {
        return;
    }
    ++matches.readable_tables_;
    while (std::getline(file, line)) {
        // The local address is the first token following the slot number.
        const auto slot = line.find(':');
        if (slot == line.npos) {
            continue;
        }
        const auto address = line.find_first_not_of(" \t", slot + 1);
        const auto colon   = address == line.npos ? line.npos : line.find(':', address);
        if (colon == line.npos || colon + 5 >= line.size() ||
            (line[colon + 5] != ' ' && line[colon + 5] != '\t')) {
            continue;
        }
        unsigned   value  = 0;
        const auto start  = line.data() + colon + 1;
        const auto parsed = std::from_chars(start, start + 4, value, 16);
        if (parsed.ec != std::errc{} || parsed.ptr != start + 4 || value != port) {
            continue;
        }
        if (!includeOwners) {
            matches.kernel_socket_ = true;
            return;
        }
        auto fields = std::string_view(line).substr(colon + 5);
        // After the local address come remote address, state, queues, timer, retransmits,
        // UID, timeout, and inode.
        for (int index = 0; index < 7; ++index) {
            NextProcField(fields);
        }
        const auto token = NextProcField(fields);
        if (!token.empty()) {
            std::uint64_t inode       = 0;
            const auto    end         = token.data() + token.size();
            const auto    parsedInode = std::from_chars(token.data(), end, inode);
            if (parsedInode.ec == std::errc{} && parsedInode.ptr == end && inode) {
                matches.inodes_.insert(inode);
                continue;
            }
        }
        matches.kernel_socket_ = true;
    }
    if (file.bad()) {
        --matches.readable_tables_;
    }
}

/**
 * @brief Compare socket links in one process descriptor directory with matched inodes.
 * @param pid Process owning the descriptor directory.
 * @param inodes Socket inodes collected from the local network namespace.
 * @param resolved Inodes for which a process owner was observed.
 * @param complete Set false on inspection failures pertinent to ownership.
 * @return True if the process owns at least one matched socket.
 */
bool ReadOwner(
    std::int64_t                             pid,
    const std::unordered_set<std::uint64_t>& inodes,
    std::unordered_set<std::uint64_t>&       resolved,
    bool&                                    complete) {
    const auto path      = "/proc/" + std::to_string(pid) + "/fd";
    auto*      directory = opendir(path.c_str());
    if (!directory) {
        if (errno != ENOENT && errno != ESRCH) {
            complete = false;
        }
        return false;
    }
    const XOS::Common::ScopeExit closeDirectory([&]() noexcept { closedir(directory); });
    bool                         owns = false;
    std::array<char, 64>         buffer;
    for (;;) {
        errno             = 0;
        const auto* entry = readdir(directory);
        if (!entry) {
            complete &= errno == 0;
            return owns;
        }
        if (entry->d_name[0] == '.') {
            continue;
        }
        const auto size = readlinkat(dirfd(directory), entry->d_name, buffer.data(), buffer.size());
        if (size < 0 && errno != ENOENT && errno != ESRCH) {
            complete = false;
        }
        if (size <= 0 || static_cast<std::size_t>(size) >= buffer.size()) {
            continue;
        }
        const std::string_view link(buffer.data(), static_cast<std::size_t>(size));
        if (!link.starts_with("socket:[") || !link.ends_with(']')) {
            continue;
        }
        std::uint64_t inode  = 0;
        const auto    last   = link.data() + link.size() - 1;
        const auto    parsed = std::from_chars(link.data() + 8, last, inode);
        if (parsed.ec == std::errc{} && parsed.ptr == last && inodes.contains(inode)) {
            resolved.insert(inode);
            owns = true;
        }
    }
}

}  // namespace

/**
 * @brief Read Linux socket occupancy and resolve visible process ownership.
 * @param port Validated nonzero local port.
 * @param protocol Validated transport.
 * @param includeOwners Whether to walk process descriptors.
 * @return A snapshot or a native occupancy error.
 */
Result<PortUsage> InspectNativePort(std::uint16_t port, PortProtocol protocol, bool includeOwners) {
    SocketMatches matches;
    if (protocol == PortProtocol::TCP) {
        ReadSocketTable(
            "/proc/thread-self/net/tcp", "/proc/self/net/tcp", port, includeOwners, matches);
        if (includeOwners || !matches.kernel_socket_) {
            ReadSocketTable(
                "/proc/thread-self/net/tcp6", "/proc/self/net/tcp6", port, includeOwners, matches);
        }
    } else {
        ReadSocketTable(
            "/proc/thread-self/net/udp", "/proc/self/net/udp", port, includeOwners, matches);
        if (includeOwners || !matches.kernel_socket_) {
            ReadSocketTable(
                "/proc/thread-self/net/udp6", "/proc/self/net/udp6", port, includeOwners, matches);
        }
    }
    PortUsage usage;
    usage.occupied_ = !matches.inodes_.empty() || matches.kernel_socket_;
    std::error_code probeError;
    if (!usage.occupied_) {
        // Procfs can omit sockets bound before listen and can be restricted on Android.
        const auto probe = ProbePort(port, protocol);
        if (probe) {
            usage.occupied_ = probe.GetValue();
        } else {
            probeError = probe.GetError();
        }
    }
    bool diagnosticsComplete = true;
    if (includeOwners && (usage.occupied_ || probeError) && protocol == PortProtocol::TCP) {
        // A bound-only socket can share the port with a listener and remain invisible in procfs.
        diagnosticsComplete = ReadBoundTcpInodes(port, matches.inodes_);
        usage.occupied_ |= !matches.inodes_.empty();
    }
    if (!usage.occupied_ && probeError) {
        return Result<PortUsage>::Failure(probeError);
    }
    usage.owners_complete_ = !usage.occupied_;
    if (includeOwners && !matches.inodes_.empty()) {
        const auto pids = ListProcPids();
        if (pids) {
            bool complete = !probeError && diagnosticsComplete && matches.readable_tables_ == 2 &&
                            !matches.kernel_socket_;
            std::unordered_set<std::uint64_t> resolved;
            for (const auto pid : pids.GetValue()) {
                if (ReadOwner(pid, matches.inodes_, resolved, complete)) {
                    usage.process_ids_.push_back(pid);
                }
            }
            std::ranges::sort(usage.process_ids_);
            usage.owners_complete_ = complete && resolved.size() == matches.inodes_.size();
        }
    }
    return Result<PortUsage>::Success(std::move(usage));
}

}  // namespace XOS::OS::Detail
