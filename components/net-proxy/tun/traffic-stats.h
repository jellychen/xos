/**
 * @file traffic-stats.h
 * @brief Holds traffic totals for one open virtual interface.
 */

#ifndef XOS_NET_PROXY_TRAFFIC_STATS_H
#define XOS_NET_PROXY_TRAFFIC_STATS_H

#include <cstdint>

namespace XOS::NetProxy {

/**
 * @brief Counts successfully transferred IP packets and their bytes.
 */
struct TrafficStats {
    /**
     * @brief Packets read from the system for delivery by the application.
     */
    std::uint64_t packets_from_system_ = 0;

    /**
     * @brief IP bytes read from the system.
     */
    std::uint64_t bytes_from_system_ = 0;

    /**
     * @brief Packets written by the application for delivery to the system.
     */
    std::uint64_t packets_to_system_ = 0;

    /**
     * @brief IP bytes written to the system.
     */
    std::uint64_t bytes_to_system_ = 0;
};

}  // namespace XOS::NetProxy

#endif  // XOS_NET_PROXY_TRAFFIC_STATS_H
