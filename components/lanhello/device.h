/**
 * @file device.h
 * @brief A device advertised and discovered on the local link.
 */

#ifndef XOS_LANHELLO_DEVICE_H
#define XOS_LANHELLO_DEVICE_H

#include <cstdint>
#include <string>
#include <vector>

namespace XOS::LanHello {

/**
 * @brief Describes an application endpoint published through LanHello.
 */
struct Device {
    /**
     * @brief DNS-SD instance identifier, stable for the lifetime of its advertisement.
     */
    std::string id_;

    /**
     * @brief User-facing UTF-8 display name.
     */
    std::string name_;

    /**
     * @brief Port of the application TCP service, in host byte order.
     */
    std::uint16_t port_ = 0;

    /**
     * @brief Numeric addresses, with a receiver-local zone on IPv6 link-local addresses.
     */
    std::vector<std::string> addresses_;
};

}  // namespace XOS::LanHello

#endif  // XOS_LANHELLO_DEVICE_H
