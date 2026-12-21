/**
 * @file device.h
 * @brief Identifies a device observed during a Bluetooth LE scan.
 */

#ifndef XOS_IO_BLUETOOTH_DEVICE_H
#define XOS_IO_BLUETOOTH_DEVICE_H

#include <optional>
#include <string>
#include <vector>

namespace XOS::Bluetooth {

/**
 * @brief Identifies a device observed during a Bluetooth LE scan.
 */
struct Device {
    /**
     * @brief Opaque device ID for use with Connect on the originating client.
     */
    std::string id_;
    /**
     * @brief Advertised or system-reported name, which can be empty.
     */
    std::string name_;
    /**
     * @brief Received signal strength in dBm, when available.
     */
    std::optional<int> rssi_;
    /**
     * @brief Advertised service UUIDs in canonical lowercase form.
     */
    std::vector<std::string> advertised_services_;
};

}  // namespace XOS::Bluetooth

#endif  // XOS_IO_BLUETOOTH_DEVICE_H
