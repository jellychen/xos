/**
 * @file usb-device.h
 * @brief Identifies a USB device visible to the host application.
 */

#ifndef NXR_PLATFORM_BACKEND_STATUS_USB_DEVICE_H
#define NXR_PLATFORM_BACKEND_STATUS_USB_DEVICE_H

#include <cstdint>
#include <optional>
#include <string>

namespace XOS::Platform {

/**
 * @brief Identifies one USB device without exposing a device serial number.
 */
struct UsbDevice {
    /**
     * @brief Opaque identity within this observation session. It may be reused after removal.
     */
    std::string id_;
    /**
     * @brief USB vendor identifier when exposed by the operating system.
     */
    std::optional<std::uint16_t> vendor_id_;
    /**
     * @brief USB product identifier when exposed by the operating system.
     */
    std::optional<std::uint16_t> product_id_;

    /**
     * @brief Compares the identity and descriptors used by status subscriptions.
     * @param other Device to compare.
     * @return True when all reported fields match.
     */
    bool operator==(const UsbDevice& other) const = default;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_STATUS_USB_DEVICE_H
