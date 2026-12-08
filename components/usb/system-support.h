/**
 * @file system-support.h
 * @brief Reports whether this build can access USB host hardware.
 */

#ifndef XOS_USB_SYSTEM_SUPPORT_H
#define XOS_USB_SYSTEM_SUPPORT_H

#include "common/types/system-support.h"

namespace XOS::Usb {

/**
 * @brief Query the USB host support included in the current build.
 * @return Support level before checking OS permissions, browser APIs, or physical devices.
 */
[[nodiscard]] SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::Usb

#endif  // XOS_USB_SYSTEM_SUPPORT_H
