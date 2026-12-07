/**
 * @file usb.h
 * @brief Provides the portable C++ entry point for USB host access.
 */

#ifndef XOS_USB_USB_H
#define XOS_USB_USB_H

#include "context.h"
#include "device-inventory.h"
#include "system-support.h"

#include <utility>

namespace XOS::Usb {

/**
 * @brief List devices visible to the current process in one call.
 * @return Visible devices or the discovery error.
 * @throws std::bad_alloc If device metadata cannot be allocated.
 */
[[nodiscard]] inline Result<std::vector<Device>> ListDevices() {
    auto context = Context::Create();
    if (!context) {
        return Result<std::vector<Device>>::Failure(context.GetError());
    }
    return context.GetValue().ListDevices();
}

/**
 * @brief Open the first matching device in a self-contained discovery context.
 * @param vendorId USB vendor identifier.
 * @param productId USB product identifier.
 * @return An owning connection, or an initialization, discovery or open error.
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

/**
 * @brief Open the first matching USB device and claim its chosen interface.
 * @param vendorId USB vendor identifier.
 * @param productId USB product identifier.
 * @param interfaceNumber Interface to claim, in 0–255.
 * @return Ready-to-use connection or the discovery, open, or claim error.
 * @throws std::bad_alloc If the device identity or connection cannot be allocated.
 */
[[nodiscard]] inline Result<DeviceHandle>
OpenDevice(std::uint16_t vendorId, std::uint16_t productId, int interfaceNumber) {
    if (!std::in_range<std::uint8_t>(interfaceNumber)) {
        return Result<DeviceHandle>::Failure({ErrorCode::INVALID_ARGUMENT, "Claim USB interface"});
    }
    auto opened = OpenDevice(vendorId, productId);
    if (!opened) {
        return opened;
    }
    const auto claimed = opened.GetValue().ClaimInterface(interfaceNumber);
    if (!claimed) {
        return Result<DeviceHandle>::Failure(claimed.GetError());
    }
    return opened;
}

/**
 * @brief Open an OS-authorized connection without starting ordinary device discovery.
 * @param systemDevice Borrowed OS handle, such as an Android UsbDeviceConnection descriptor.
 *                     Keep it valid until the returned connection has closed.
 * @return An owning connection or the initialization or open error.
 * @throws std::bad_alloc If the context or connection cannot be allocated.
 */
[[nodiscard]] inline Result<DeviceHandle> OpenSystemDevice(std::intptr_t systemDevice) {
    auto context = Context::CreateForSystemDevice();
    if (!context) {
        return Result<DeviceHandle>::Failure(context.GetError());
    }
    return context.GetValue().WrapSystemDevice(systemDevice);
}

}  // namespace XOS::Usb

#endif  // XOS_USB_USB_H
