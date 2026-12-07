/**
 * @file network-interfaces-status.h
 * @brief Contains the network interface inventory for the current system session.
 */

#ifndef NXR_PLATFORM_BACKEND_STATUS_NETWORK_INTERFACES_STATUS_H
#define NXR_PLATFORM_BACKEND_STATUS_NETWORK_INTERFACES_STATUS_H

#include "network-interface.h"

namespace XOS::Platform {

/**
 * @brief Snapshot of the interfaces a local system provider can enumerate.
 */
struct NetworkInterfacesStatus {
    /**
     * @brief Interfaces visible to the application, including virtual and loopback interfaces.
     */
    std::vector<NetworkInterface> interfaces_;

    /**
     * @brief Compares inventories for subscription change detection.
     * @return True when the interfaces and their reported state match.
     */
    bool operator==(const NetworkInterfacesStatus&) const = default;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_STATUS_NETWORK_INTERFACES_STATUS_H
