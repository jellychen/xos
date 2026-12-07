/**
 * @file device-strings.h
 * @brief Reports optional USB identity strings independently of their read errors.
 */

#ifndef XOS_USB_DEVICE_STRINGS_H
#define XOS_USB_DEVICE_STRINGS_H

#include "error.h"

#include <optional>
#include <string>

namespace XOS::Usb {

/**
 * @brief UTF-8 strings reported by device firmware.
 * @details An absent optional means the descriptor did not advertise the corresponding string.
 *          Each advertised string retains its own success or failure.
 */
struct DeviceStrings {
    /**
     * @brief Manufacturer, product description, and device serial number.
     */
    std::optional<Result<std::string>> manufacturer_;
    std::optional<Result<std::string>> product_;
    std::optional<Result<std::string>> serial_;
};

}  // namespace XOS::Usb

#endif  // XOS_USB_DEVICE_STRINGS_H
