/**
 * @file port-usage.h
 * @brief Queries local IPv4 and IPv6 port use and its visible process owners.
 */

#ifndef NXR_OS_PORT_USAGE_H
#define NXR_OS_PORT_USAGE_H

#include "port-protocol.h"
#include "result.h"

#include <cstdint>
#include <vector>

namespace XOS::OS {

/**
 * @brief Snapshot of a nonzero local port for one transport.
 */
struct PortUsage {
    /**
     * @brief A native endpoint uses the port or an exclusive wildcard bind reports a conflict.
     */
    bool occupied_ = false;

    /**
     * @brief Sorted unique positive PIDs of visible owners. Resolve them with GetProcessInfo().
     */
    std::vector<std::int64_t> process_ids_;

    /**
     * @brief True when both occupancy and ownership were determined from available observations.
     * @details False when permissions, kernel-only sockets, or an unavailable owner provider
     *          prevent the backend from identifying every owner.
     */
    bool owners_complete_ = true;
};

/**
 * @brief Query occupancy without enumerating process owners.
 * @param port Local port (1–65535).
 * @param protocol Transport to inspect in the current network namespace.
 * @return Occupancy, an access error, or unsupported.
 */
[[nodiscard]] Result<bool> IsPortOccupied(int port, PortProtocol protocol = PortProtocol::TCP);

/**
 * @brief Inspect local port occupancy and any visible owner PIDs.
 * @param port Local port (1–65535).
 * @param protocol Transport to inspect in the current network namespace.
 * @return Snapshot, an access error, or unsupported. This snapshot does not reserve the port.
 */
[[nodiscard]] Result<PortUsage> GetPortUsage(int port, PortProtocol protocol = PortProtocol::TCP);

}  // namespace XOS::OS

#endif  // NXR_OS_PORT_USAGE_H
