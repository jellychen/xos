/**
 * @file input-devices-status.h
 * @brief Captures the attached input devices visible to the platform provider.
 */

#ifndef NXR_PLATFORM_BACKEND_STATUS_INPUT_DEVICES_STATUS_H
#define NXR_PLATFORM_BACKEND_STATUS_INPUT_DEVICES_STATUS_H

#include "input-device.h"

#include <vector>

namespace XOS::Platform {

/**
 * @brief Input device inventory with an explicit list of roles the provider can inspect.
 */
struct InputDevicesStatus {
    /**
     * @brief Currently attached devices, with one record per reported role.
     */
    std::vector<InputDevice> devices_;
    /**
     * @brief Roles included in enumeration even when no device of that role is present.
     */
    std::vector<InputDeviceKind> supported_kinds_;

    /**
     * @brief Compares snapshots for change detection.
     * @return True when the attached devices and supported roles match.
     */
    bool operator==(const InputDevicesStatus&) const = default;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_STATUS_INPUT_DEVICES_STATUS_H
