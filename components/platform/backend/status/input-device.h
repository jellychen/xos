/**
 * @file input-device.h
 * @brief Describes an attached input device without listening to its input events.
 */

#ifndef NXR_PLATFORM_BACKEND_STATUS_INPUT_DEVICE_H
#define NXR_PLATFORM_BACKEND_STATUS_INPUT_DEVICE_H

#include <string>

namespace XOS::Platform {

/**
 * @brief Roles exposed by a system input device.
 */
enum class InputDeviceKind {
    /** @brief Physical keyboard reported by the input provider. */
    KEYBOARD,
    /** @brief Mouse or an accessory exposed as a mouse. */
    MOUSE,
    /** @brief Touchpad separately identified by the provider. */
    TOUCHPAD,
    /** @brief Game controller or joystick. */
    GAMEPAD
};

/**
 * @brief One input device and a role reported by its provider.
 */
struct InputDevice {
    /**
     * @brief Opaque device identifier, meaningful within the current provider.
     */
    std::string id_;
    /**
     * @brief System-provided display name, when available.
     */
    std::string name_;
    /**
     * @brief Role of this record. A device can expose more than one role.
     */
    InputDeviceKind kind_ = InputDeviceKind::KEYBOARD;

    /**
     * @brief Compares the reported identity and role.
     * @return True when all fields match.
     */
    bool operator==(const InputDevice&) const = default;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_STATUS_INPUT_DEVICE_H
