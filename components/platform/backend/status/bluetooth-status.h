/**
 * @file bluetooth-status.h
 * @brief Status of the local Bluetooth adapter.
 */

#ifndef NXR_PLATFORM_BACKEND_STATUS_BLUETOOTH_STATUS_H
#define NXR_PLATFORM_BACKEND_STATUS_BLUETOOTH_STATUS_H

#include "status-kind.h"

#include <optional>
#include <string>

namespace XOS::Platform {

/**
 * @brief Status of the local Bluetooth adapter.
 */
struct BluetoothStatus {
    /**
     * @brief Power and availability state of the adapter.
     */
    BluetoothState state_ = BluetoothState::UNKNOWN;
    /**
     * @brief Operating-system adapter identifier, when reported.
     */
    std::optional<std::string> adapter_;

    /**
     * @brief Compares snapshots for change detection.
     * @return True when all reported fields are equal.
     */
    bool operator==(const BluetoothStatus&) const = default;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_STATUS_BLUETOOTH_STATUS_H
