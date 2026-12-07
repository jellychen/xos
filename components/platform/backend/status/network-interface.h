/**
 * @file network-interface.h
 * @brief Describes one network interface visible to the current process.
 */

#ifndef NXR_PLATFORM_BACKEND_STATUS_NETWORK_INTERFACE_H
#define NXR_PLATFORM_BACKEND_STATUS_NETWORK_INTERFACE_H

#include "ip-address.h"

#include <vector>

namespace XOS::Platform {

/**
 * @brief Contains the local addresses and observable state of a network interface.
 */
struct NetworkInterface {
    /**
     * @brief Opaque identity for comparing interfaces from the same provider.
     */
    std::string id_;
    /**
     * @brief System-provided interface name or display label.
     */
    std::string name_;
    /**
     * @brief Native interface index, when exposed by the operating system.
     */
    std::optional<std::uint32_t> index_;
    /**
     * @brief Current six-octet MAC address in colon-separated hexadecimal, when visible.
     */
    std::optional<std::string> mac_address_;
    /**
     * @brief System-reported interface up state, independent of Internet connectivity.
     */
    std::optional<bool> up_;
    /**
     * @brief True for a loopback interface, when the system reports its type.
     */
    std::optional<bool> loopback_;
    /**
     * @brief Local unicast addresses assigned to this interface, including link-local addresses.
     */
    std::vector<IpAddress> addresses_;

    /**
     * @brief Compares reported interface state and addresses.
     * @return True when all fields match.
     */
    bool operator==(const NetworkInterface&) const = default;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_STATUS_NETWORK_INTERFACE_H
