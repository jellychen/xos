/**
 * @file characteristic.h
 * @brief Describes a remote GATT characteristic.
 */

#ifndef XOS_IO_BLUETOOTH_CHARACTERISTIC_H
#define XOS_IO_BLUETOOTH_CHARACTERISTIC_H

#include <string>

namespace XOS::Bluetooth {

/**
 * @brief Describes a remote GATT characteristic.
 */
struct Characteristic {
    /**
     * @brief Canonical lowercase GATT characteristic UUID.
     */
    std::string uuid_;
    /**
     * @brief Whether reads are advertised.
     */
    bool can_read_ = false;
    /**
     * @brief Whether acknowledged writes are advertised.
     */
    bool can_write_ = false;
    /**
     * @brief Whether unacknowledged writes are advertised.
     */
    bool can_write_without_response_ = false;
    /**
     * @brief Whether notifications are advertised.
     */
    bool can_notify_ = false;
    /**
     * @brief Whether indications are advertised.
     */
    bool can_indicate_ = false;
};

}  // namespace XOS::Bluetooth

#endif  // XOS_IO_BLUETOOTH_CHARACTERISTIC_H
