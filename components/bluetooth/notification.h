/**
 * @file notification.h
 * @brief Holds an incoming GATT notification or indication.
 */

#ifndef XOS_IO_BLUETOOTH_NOTIFICATION_H
#define XOS_IO_BLUETOOTH_NOTIFICATION_H

#include <cstdint>
#include <string>
#include <vector>

namespace XOS::Bluetooth {

/**
 * @brief Owned Bluetooth value bytes.
 */
using Bytes = std::vector<std::uint8_t>;

/**
 * @brief Holds an incoming GATT notification or indication.
 */
struct Notification {
    /**
     * @brief Canonical UUID of the containing service.
     */
    std::string service_uuid_;
    /**
     * @brief Canonical UUID of the sending characteristic.
     */
    std::string characteristic_uuid_;
    /**
     * @brief Owned bytes received from the device.
     */
    Bytes value_;
};

}  // namespace XOS::Bluetooth

#endif  // XOS_IO_BLUETOOTH_NOTIFICATION_H
