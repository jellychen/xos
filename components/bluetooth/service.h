/**
 * @file service.h
 * @brief Describes a remote GATT service and its characteristics.
 */

#ifndef XOS_IO_BLUETOOTH_SERVICE_H
#define XOS_IO_BLUETOOTH_SERVICE_H

#include "characteristic.h"

#include <string>
#include <vector>

namespace XOS::Bluetooth {

/**
 * @brief Describes a remote GATT service and its characteristics.
 */
struct Service {
    /**
     * @brief Canonical lowercase GATT service UUID.
     */
    std::string uuid_;
    /**
     * @brief Characteristics discovered for the service.
     */
    std::vector<Characteristic> characteristics_;
};

}  // namespace XOS::Bluetooth

#endif  // XOS_IO_BLUETOOTH_SERVICE_H
