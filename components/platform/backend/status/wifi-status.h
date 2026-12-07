/**
 * @file wifi-status.h
 * @brief Status of the current Wi-Fi interface and its connection.
 */

#ifndef NXR_PLATFORM_BACKEND_STATUS_WIFI_STATUS_H
#define NXR_PLATFORM_BACKEND_STATUS_WIFI_STATUS_H

#include <optional>
#include <string>

namespace XOS::Platform {

/**
 * @brief Status of the current Wi-Fi interface and its connection.
 */
struct WifiStatus {
    /**
     * @brief Whether the Wi-Fi radio is enabled.
     */
    std::optional<bool> enabled_;
    /**
     * @brief Whether the interface is associated.
     */
    std::optional<bool> connected_;
    /**
     * @brief Received signal strength in dBm, when available.
     */
    std::optional<int> rssi_dbm_;
    /**
     * @brief Platform signal quality as a percentage from 0 to 100.
     */
    std::optional<int> quality_percent_;
    /**
     * @brief Network name, subject to operating-system permissions.
     */
    std::optional<std::string> ssid_;
    /**
     * @brief Channel frequency in MHz, if reported.
     */
    std::optional<int> frequency_mhz_;
    /**
     * @brief Transmit rate in megabits per second, if reported.
     */
    std::optional<double> tx_rate_mbps_;

    /**
     * @brief Compares snapshots for change detection.
     * @return True when all reported fields are equal.
     */
    bool operator==(const WifiStatus&) const = default;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_STATUS_WIFI_STATUS_H
