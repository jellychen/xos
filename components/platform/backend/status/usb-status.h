/**
 * @file usb-status.h
 * @brief Captures the current USB inventory.
 */

#ifndef NXR_PLATFORM_BACKEND_STATUS_USB_STATUS_H
#define NXR_PLATFORM_BACKEND_STATUS_USB_STATUS_H

#include "usb-device.h"

#include <vector>

namespace XOS::Platform {

/**
 * @brief Lists the USB devices visible to the current operating system session.
 */
struct UsbStatus {
    /**
     * @brief Devices ordered by their observation identities.
     */
    std::vector<UsbDevice> devices_;

    /**
     * @brief Compares two normalized USB inventories.
     * @param other Snapshot from the same provider.
     * @return True when the inventories match.
     */
    bool operator==(const UsbStatus& other) const = default;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_STATUS_USB_STATUS_H
