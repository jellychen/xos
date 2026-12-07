/**
 * @file usb-event.h
 * @brief Describes device attachment and removal notifications.
 */

#ifndef NXR_PLATFORM_BACKEND_STATUS_USB_EVENT_H
#define NXR_PLATFORM_BACKEND_STATUS_USB_EVENT_H

#include "../result.h"
#include "usb-device.h"

#include <functional>
#include <vector>

namespace XOS::Platform {

/**
 * @brief Distinguishes USB attachment from removal.
 */
enum class UsbEventKind {
    /**
     * @brief A device entered the observed inventory.
     */
    ATTACHED,
    /**
     * @brief A device left the observed inventory.
     */
    DETACHED
};

/**
 * @brief Carries the affected device and the direction of a USB change.
 */
struct UsbEvent {
    /**
     * @brief Attachment or removal direction.
     */
    UsbEventKind kind_;
    /**
     * @brief Descriptors from the inventory where the device was present.
     */
    UsbDevice device_;
};

/**
 * @brief Receives one batch of USB changes or a recoverable observation error.
 */
using UsbCallback = std::function<void(const Result<std::vector<UsbEvent>>&)>;

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_STATUS_USB_EVENT_H
