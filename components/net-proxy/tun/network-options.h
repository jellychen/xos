/**
 * @file network-options.h
 * @brief Holds settings for opening a native layer-three interface.
 */

#ifndef XOS_NET_PROXY_NETWORK_OPTIONS_H
#define XOS_NET_PROXY_NETWORK_OPTIONS_H

#include <cstdint>
#include <filesystem>
#include <string>

namespace XOS::NetProxy {

/**
 * @brief Selects a native interface name, MTU and optional connected subnet.
 */
struct NetworkOptions {
    /**
     * @brief Optional interface name. Empty lets the backend choose.
     */
    std::string name_{};

    /**
     * @brief Maximum transmission unit in IP bytes, from 1280 through 65535.
     */
    std::uint16_t mtu_ = 1500;

    /**
     * @brief Optional interface address in CIDR notation, such as 10.44.0.1/24.
     */
    std::string address_{};

    /**
     * @brief Absolute path to a trusted signed Wintun DLL on Windows.
     */
    std::filesystem::path driver_path_{};

    /**
     * @brief Use optional Linux io_uring batching when supported. Other backends use their
     * defaults.
     */
    bool enable_native_batching_ = true;
};

}  // namespace XOS::NetProxy

#endif  // XOS_NET_PROXY_NETWORK_OPTIONS_H
