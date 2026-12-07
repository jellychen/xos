/**
 * @file usb.h
 * @brief Provides the portable C++ entry point for USB host access.
 */

#ifndef XOS_USB_USB_H
#define XOS_USB_USB_H

#include "context.h"
#include "system-support.h"

namespace XOS::Usb {

/**
 * @brief Open the first matching device in a self-contained discovery context.
 * @param vendorId USB vendor identifier.
 * @param productId USB product identifier.
 * @return A connection that keeps its context alive, or an initialization, discovery or open error.
 * @throws std::bad_alloc If the context, device snapshot or connection cannot be allocated.
 */
[[nodiscard]] inline Result<DeviceHandle> OpenDevice(
    std::uint16_t vendorId,
    std::uint16_t productId) {
    auto context = Context::Create();
    if (!context) {
        return Result<DeviceHandle>::Failure(context.GetError());
    }
    return context.GetValue().Open(vendorId, productId);
}

}  // namespace XOS::Usb

#endif  // XOS_USB_USB_H
