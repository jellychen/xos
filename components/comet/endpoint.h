/**
 * @file endpoint.h
 * @brief Holds an IPv4 or IPv6 address and transport port.
 */

#ifndef XOS_COMET_ENDPOINT_H
#define XOS_COMET_ENDPOINT_H

#include <cstdint>
#include <string>

namespace XOS::Comet {

/**
 * @brief An owned network endpoint.
 */
struct Endpoint {
    /**
     * @brief Numeric listen address or client hostname/address.
     */
    std::string host_ = "127.0.0.1";
    /**
     * @brief Port in host byte order. A listener may request an ephemeral port with zero.
     */
    std::uint16_t port_ = 0;
    /**
     * @brief Number of contiguous shard ports starting at port_.
     */
    std::uint16_t shards_ = 1;
};

}  // namespace XOS::Comet

#endif
