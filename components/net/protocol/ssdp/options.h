/**
 * @file options.h
 * @brief Search target, route and limits for one SSDP discovery operation.
 */

#ifndef NXR_NET_PROTOCOL_SSDP_OPTIONS_H
#define NXR_NET_PROTOCOL_SSDP_OPTIONS_H

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>

namespace Net {

/**
 * @brief Controls a multicast search or a directed search for a known device.
 */
struct SsdpOptions {
    /**
     * @brief UPnP search target, such as ssdp:all, upnp:rootdevice or a service URN.
     */
    std::string search_target_ = "ssdp:all";

    /**
     * @brief Numeric address of a known device. Empty selects link-local multicast.
     */
    std::string address_;

    /**
     * @brief IPv4 address of the outgoing multicast interface. Empty uses the system route.
     */
    std::string ipv4_interface_;

    /**
     * @brief A nonzero native interface index selects IPv6 link-local multicast.
     */
    std::uint32_t ipv6_interface_ = 0;

    /**
     * @brief UDP destination port, ordinarily 1900.
     */
    std::uint16_t port_ = 1900;

    /**
     * @brief Total search time, including queue time. Must be between 1 ms and 60 s.
     */
    std::chrono::milliseconds timeout_{2000};

    /**
     * @brief Stop after this many distinct advertisements. Must be between 1 and 128.
     */
    std::size_t max_results_ = 64;
};

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_SSDP_OPTIONS_H
