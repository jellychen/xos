/**
 * @file port-inspection.h
 * @brief Declares the native port ownership and bind-probe providers.
 */

#ifndef NXR_OS_BACKEND_PORT_INSPECTION_H
#define NXR_OS_BACKEND_PORT_INSPECTION_H

#include "../port-usage.h"

namespace XOS::OS::Detail {

/**
 * @brief Check a local port by trying exclusive wildcard binds without listening.
 * @param port Validated nonzero local port.
 * @param protocol Validated transport.
 * @return True for a port conflict; otherwise false or the native probe failure.
 */
Result<bool> ProbePort(std::uint16_t port, PortProtocol protocol);

/**
 * @brief Inspect the platform's socket table or process descriptor inventory.
 * @param port Validated nonzero local port.
 * @param protocol Validated transport.
 * @param includeOwners Whether process IDs are needed.
 * @return Occupancy and optional ownership, or an error.
 */
Result<PortUsage> InspectNativePort(std::uint16_t port, PortProtocol protocol, bool includeOwners);

}  // namespace XOS::OS::Detail

#endif  // NXR_OS_BACKEND_PORT_INSPECTION_H
