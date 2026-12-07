/**
 * @file proxy-options.h
 * @brief Specifies a manual system HTTP proxy.
 */

#ifndef XOS_NET_PROXY_PROXY_OPTIONS_H
#define XOS_NET_PROXY_PROXY_OPTIONS_H

#include <cstdint>
#include <string>
#include <vector>

namespace XOS::NetProxy {

/**
 * @brief Configures the same HTTP proxy for HTTP and HTTPS destinations.
 */
struct ProxyOptions {
    /**
     * @brief ASCII hostname or unbracketed numeric IP address of the proxy.
     */
    std::string host_;

    /**
     * @brief TCP port of the proxy, from 1 through 65535.
     */
    std::uint16_t port_ = 0;

    /**
     * @brief Host names and domain patterns excluded from the proxy, using native matching rules.
     */
    std::vector<std::string> bypass_;
};

}  // namespace XOS::NetProxy

#endif  // XOS_NET_PROXY_PROXY_OPTIONS_H
