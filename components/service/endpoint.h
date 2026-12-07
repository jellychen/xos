/**
 * @file endpoint.h
 * @brief Describes the local address of a service listener.
 */

#ifndef XOS_SERVICE_ENDPOINT_H
#define XOS_SERVICE_ENDPOINT_H

#include <cstdint>
#include <string_view>

namespace XOS::Service {

/**
 * @brief Requests an IPv4 or IPv6 listener, on loopback by default.
 */
struct Endpoint {
    std::uint16_t    port_    = 0;            ///< Local port. Zero chooses a free port.
    std::string_view address_ = "127.0.0.1";  ///< Borrowed numeric IP, read only during binding.
};

}  // namespace XOS::Service

#endif  // XOS_SERVICE_ENDPOINT_H
