/**
 * @file device.h
 * @brief Identifies an enumerated USB device and opens a connection to it.
 */

#ifndef XOS_USB_DEVICE_H
#define XOS_USB_DEVICE_H

#include "device-handle.h"
#include "device-info.h"
#include "endpoint.h"

#include <memory>
#include <vector>

struct libusb_device;

namespace XOS::Usb {

class Context;

/**
 * @brief A copyable reference to an enumerated USB device.
 * @details Keeps its originating context alive. The physical device can disconnect at any time.
 */
class Device final {
public:

    /**
     * @brief Access the cached device descriptor and topology.
     * @return Metadata valid for the lifetime of this reference.
     */
    [[nodiscard]] const DeviceInfo& GetInfo() const noexcept;

    /**
     * @brief List endpoints from every interface and alternate setting in a configuration.
     * @param configurationIndex Zero-based descriptor index.
     * @return Endpoint list, or a descriptor retrieval error.
     * @throws std::bad_alloc If the endpoint list cannot be allocated.
     */
    [[nodiscard]] Result<std::vector<Endpoint>> GetEndpoints(
        std::uint8_t configurationIndex = 0) const;

    /**
     * @brief Open this particular physical device.
     * @return An owning connection, or an error such as access denied or device disconnected.
     * @throws std::bad_alloc If the owning connection cannot be allocated.
     */
    [[nodiscard]] Result<DeviceHandle> Open() const;

    /**
     * @brief Borrow the original device for calls from native.h.
     * @return A libusb device pointer valid while a copy of this reference remains alive.
     */
    [[nodiscard]] libusb_device* GetNativeHandle() const noexcept;

private:

    friend class Context;

    /**
     * @brief Adopt a reference retained by the context.
     * @param device Device reference with a deleter that retains the context.
     * @param info Snapshot of the device descriptor.
     */
    Device(std::shared_ptr<libusb_device>&& device, const DeviceInfo& info) noexcept;

    /**
     * @brief Retained native device with the context held by its deleter.
     */
    std::shared_ptr<libusb_device> device_;

    /**
     * @brief Metadata cached when the device was enumerated.
     */
    DeviceInfo info_;
};

}  // namespace XOS::Usb

#endif  // XOS_USB_DEVICE_H
